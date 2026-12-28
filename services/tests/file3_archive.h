// A made-up DATA.BIN for the tests of FILE3: its directory as bytes, and a disc whose sectors are computed when they
// are read.
#pragma once

#include "file3.h"
#include "service.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace services::tests {

struct ArchiveFile {
    std::string path; // "dir/sub/name"
    std::uint32_t sector = 0, size = 0;
};

class MadeArchive {
public:
    static constexpr std::uint32_t begin = 1000; // its first sector on the disc

    // Directories come from the paths. They get their entries in the order of the names, each before those below it.
    explicit MadeArchive(std::vector<ArchiveFile> files) : files_(std::move(files)) {
        std::ranges::sort(files_, {}, [](const ArchiveFile& f) { return std::pair{directory_of(f.path), f.path}; });
        for (const ArchiveFile& file : files_)
            for (std::string directory = directory_of(file.path);; directory = directory_of(directory)) {
                if (std::ranges::find(directories_, directory) == directories_.end()) directories_.push_back(directory);
                if (directory.empty()) break;
            }
        std::ranges::sort(directories_);
        std::uint32_t sector = 0;
        for (ArchiveFile& file : files_) {
            file.sector = sector;
            sector += file.size / 2048 + 2; // a sector between them
        }
        build();
    }

    [[nodiscard]] const std::vector<ArchiveFile>& files() const { return files_; }
    [[nodiscard]] const std::vector<std::string>& directories() const { return directories_;
        } // the first one is the root, ""
    [[nodiscard]] const Bytes& index() const { return index_; }

    // Every byte of the disc follows from its place.
    static void read(std::uint32_t sector, std::uint32_t count, std::uint8_t* to) {
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t value = (sector + i) * 0x9E3779B1u + 1;
            for (std::uint32_t k = 0; k < 2048; k += 4) {
                value = value * 1664525u + 1013904223u;
                const std::uint32_t mixed = value ^ value >> 15;
                std::memcpy(to + i * 2048 + k, &mixed, 4);
            }
        }
    }
    // Bytes of a file from `offset`, also behind its end.
    static Bytes content(const ArchiveFile& file, std::uint32_t offset, std::uint32_t size) {
        const std::uint32_t first = offset / 2048, last = (offset + size + 2047) / 2048;
        Bytes sectors((last - first) * 2048);
        read(begin + file.sector + first, last - first, sectors.data());
        const auto from = sectors.begin() + offset % 2048;
        return Bytes(from, from + size);
    }

private:
    static std::string directory_of(const std::string& path) {
        const auto slash = path.rfind('/');
        return slash == std::string::npos ? std::string{} : path.substr(0, slash);
    }
    static std::string leaf_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }
    static std::uint32_t entry_bytes(std::uint32_t head, const std::string& name) {
        return (head + static_cast<std::uint32_t>(name.size()) + 1 + 3) & ~3u;
    }
    static std::uint16_t hash(const std::string& path) {
        std::uint32_t value = 0xFFFF;
        for (const char c : path) {
            value ^= static_cast<std::uint8_t>(c);
            for (int bit = 0; bit < 8; ++bit) value = value & 1 ? value >> 1 ^ 0x8408 : value >> 1;
        }
        return static_cast<std::uint16_t>(value);
    }

    void build() {
        // Directories: the length of all below is known only when they have their places.
        std::vector<std::uint32_t> directory_at;
        std::uint32_t directory_end = 0;
        for (const std::string& name : directories_) {
            directory_at.push_back(directory_end);
            directory_end += entry_bytes(8, leaf_of(name));
        }
        const auto place_of = [&](const std::string& name) {
            return directory_at[static_cast<std::size_t>(std::ranges::find(directories_, name) - directories_.begin())];
        };
        std::vector<std::uint32_t> file_at;
        std::uint32_t file_end = 4; // 0 would mean "no files"
        for (const ArchiveFile& file : files_) {
            file_at.push_back(file_end);
            file_end += entry_bytes(12, leaf_of(file.path));
        }
        const std::uint32_t hashes = 32, count = static_cast<std::uint32_t>(files_.size());
        const std::uint32_t directory_table = hashes + count * 4, file_table = directory_table + directory_end;
        index_.assign(file_table + file_end + 16, 0);
        std::memcpy(index_.data(), "VFI", 4);
        put(index_, 16, static_cast<std::uint16_t>(count));
        put(index_, 18, static_cast<std::uint16_t>(directories_.size()));
        put(index_, 20, file_table);
        put(index_, 24, directory_table);

        for (std::size_t i = 0; i < directories_.size(); ++i) {
            const std::string& name = directories_[i];
            std::uint32_t end = directory_end;
            for (std::size_t k = i + 1; k < directories_.size(); ++k)
                if (!name.empty() && !directories_[k].starts_with(name + '/')) { end = directory_at[k]; break; }
            const std::uint32_t at = directory_table + directory_at[i];
            put(index_, at, static_cast<std::uint16_t>(entry_bytes(8, leaf_of(name))));
            put(index_, at + 2, static_cast<std::uint16_t>(end - directory_at[i]));
            put(index_, at + 4, static_cast<std::uint16_t>(place_of(directory_of(name))));
            for (std::size_t k = files_.size(); k-- > 0;)
                if (directory_of(files_[k].path) == name) put(index_, at + 6,
                    static_cast<std::uint16_t>(file_at[k] / 4));
            std::ranges::copy(leaf_of(name), index_.begin() + at + 8);
        }
        std::vector<std::pair<std::uint16_t, std::uint32_t>> order;
        for (std::size_t i = 0; i < files_.size(); ++i) {
            const std::string leaf = leaf_of(files_[i].path);
            const std::uint32_t at = file_table + file_at[i];
            put(index_, at, static_cast<std::uint16_t>(entry_bytes(12, leaf)));
            put(index_, at + 2, static_cast<std::uint16_t>(place_of(directory_of(files_[i].path))));
            put(index_, at + 4, files_[i].sector);
            put(index_, at + 8, files_[i].size);
            std::ranges::copy(leaf, index_.begin() + at + 12);
            order.emplace_back(hash(files_[i].path), file_at[i] / 4);
        }
        // The end of the table must not look like another file of the last directory.
        put(index_, file_table + file_end + 2, std::uint16_t{0xFFFF});
        std::ranges::sort(order);
        for (std::size_t i = 0; i < order.size(); ++i) {
            put(index_, hashes + i * 4, order[i].first);
            put(index_, hashes + i * 4 + 2, static_cast<std::uint16_t>(order[i].second));
        }
    }

    std::vector<ArchiveFile> files_;
    std::vector<std::string> directories_;
    Bytes index_;
};

// One request as the game writes it into the ring.
inline Bytes request(std::uint32_t number, std::uint32_t client, std::uint32_t id,
    std::initializer_list<std::uint32_t> values,
                     const std::string& path = {}, std::size_t path_at = 32) {
    Bytes packet(path.empty() ? 32 : (path_at + path.size() + 1 + 15) & ~std::size_t{15});
    put(packet, 0, static_cast<std::uint32_t>(packet.size()));
    put(packet, 4, number);
    put(packet, 8, client);
    put(packet, 12, id);
    std::size_t at = 16;
    for (const std::uint32_t value : values) {
        put(packet, at, value);
        at += 4;
    }
    std::ranges::copy(path, packet.begin() + static_cast<std::ptrdiff_t>(path.empty() ? 0 : path_at));
    return packet;
}

// FILE, the module of the Japanese disc, has another form of "open".
inline Bytes open_request(File3::Format format, std::uint32_t client, std::uint32_t id, std::uint32_t flags, const std::string& path,
                          std::uint32_t from = 0, std::uint32_t end = 0) { // only FILE3 knows the last two
    constexpr std::uint32_t mode = 1, rights = 0x1FF; // for ioman: read, everybody may
    if (format == File3::Format::file) return request(3, client, id, {mode, rights, flags}, path, 28);
    return request(3, client, id, {mode, rights | flags << 16, from, end}, path);
}
struct Loaded {
    std::uint32_t target = 0, offset = 0, bytes = 0;
    bool to_second_processor = false; // FILE takes no notice of it
};
inline Bytes load_request(std::uint32_t client, std::uint32_t id, const Loaded& what, std::uint32_t flags,
                          const std::string& path) {
    return request(11, client, id, {what.target, what.offset, what.bytes, flags | std::uint32_t{what.to_second_processor} << 16}, path);
}

} // namespace services::tests
