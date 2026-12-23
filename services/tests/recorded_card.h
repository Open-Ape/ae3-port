// Makes a card folder (card_folder.h) out of the pages of a memory card that a recording has. Only what the original read or
// wrote is known: the rest of a file is zeros.
//
// The layout is that of the PlayStation 2's card file system: a head, a table of clusters with two levels above it, and
// directories with entries of 512 bytes.
#pragma once

#include "card_folder.h"
#include "service.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

class RecordedCard {
public:
    using Pages = std::map<std::uint32_t, services::Bytes>; // by number; the first 512 bytes are data

    explicit RecordedCard(const Pages& pages) : pages_(pages) {}

    // False if the recording does not have the head of a formatted card.
    bool write_to(const std::filesystem::path& folder) {
        const services::Bytes head = page(0);
        if (services::text(head, 0, 28) != "Sony PS2 Memory Card Format ") return false;
        first_cluster_ = services::word(head, 0x34);
        for (std::uint32_t i = 0; i < tables_.size(); ++i) tables_[i] = services::word(head, 0x50 + i * 4);
        const std::uint32_t root = services::word(head, 0x3C);
        const services::Bytes self = cluster(root);
        index_ << "memory card folder 1\nformatted\n/\n" << line_of(0, self) << '\n';
        directory(root, services::word(self, 4), folder, "");
        std::filesystem::create_directories(folder);
        std::ofstream(folder / services::CardFolder::index_name, std::ios::binary) << index_.str();
        return true;
    }
    unsigned files = 0, known_files = 0; // known: with all their contents

private:
    static constexpr std::uint32_t entry_size = 512, cluster_size = 1024, last = 0xFFFFFFFF, chained = 0x80000000;

    [[nodiscard]] services::Bytes page(std::uint32_t number) const {
        const auto found = pages_.find(number);
        return found == pages_.end() ? services::Bytes{} : found->second;
    }
    [[nodiscard]] services::Bytes absolute_cluster(std::uint32_t number) {
        services::Bytes data;
        for (std::uint32_t i = 0; i < 2; ++i) {
            services::Bytes half = page(number * 2 + i);
            if (half.empty()) ++unknown_pages_;
            half.resize(512);
            data.insert(data.end(), half.begin(), half.end());
        }
        return data;
    }
    [[nodiscard]] services::Bytes cluster(std::uint32_t number) { return absolute_cluster(first_cluster_ + number); }
    [[nodiscard]] std::uint32_t next(std::uint32_t number) {
        const services::Bytes above = absolute_cluster(tables_[number / 256 / 256]);
        const services::Bytes table = absolute_cluster(services::word(above, number / 256 % 256 * 4));
        const std::uint32_t value = services::word(table, number % 256 * 4);
        return value != last && (value & chained) ? value & ~chained : last;
    }

    // As card_folder.cpp writes it: place, mode, attributes, size, both times.
    static std::string line_of(std::uint32_t place, services::View entry) {
        std::ostringstream line;
        line << std::hex << place << ' ' << services::get<std::uint16_t>(entry, 0) << ' ' << services::word(entry, 0x20) << ' '
             << services::word(entry, 4) << ' ';
        for (const std::size_t time : {0x08, 0x18}) {
            for (std::size_t i = 0; i < 8; ++i) {
                char text[3];
                std::snprintf(text, sizeof text, "%02x", static_cast<unsigned>(entry[time + i]));
                line << text;
            }
            if (time == 0x08) line << ' ';
        }
        return line.str();
    }

    void directory(std::uint32_t first, std::uint32_t entries, const std::filesystem::path& folder, const std::string& path) {
        std::filesystem::create_directories(folder);
        std::uint32_t at = first;
        services::Bytes data;
        for (std::uint32_t i = 0; i < entries && at != last; ++i) {
            if (i % 2 == 0) {
                if (i) at = next(at);
                if (at == last) return;
                data = cluster(at);
            }
            const services::View entry = services::View(data).subspan(i % 2 * entry_size, entry_size);
            const std::uint16_t mode = services::get<std::uint16_t>(entry, 0);
            if (i < 2 || !(mode & services::card_mode::exists)) continue;
            const std::string name = services::CardFolder::host_name(services::text(entry, 0x40, 32));
            index_ << path << name << '\n' << line_of(i, entry) << '\n';
            const std::uint32_t begin = services::word(entry, 0x10), size = services::word(entry, 4);
            if (mode & services::card_mode::folder) directory(begin, size, folder / name, path + name + '/');
            else file(begin, size, folder / name);
        }
    }

    void file(std::uint32_t at, std::uint32_t size, const std::filesystem::path& to) {
        ++files;
        const unsigned unknown_before = unknown_pages_;
        services::Bytes data;
        while (at != last && data.size() < size) {
            const services::Bytes part = cluster(at);
            data.insert(data.end(), part.begin(), part.end());
            at = next(at);
        }
        known_files += unknown_pages_ == unknown_before && data.size() >= size;
        data.resize(size);
        std::ofstream(to, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(size));
    }

    const Pages& pages_;
    std::uint32_t first_cluster_ = 0;
    unsigned unknown_pages_ = 0;
    std::array<std::uint32_t, 32> tables_{};
    std::ostringstream index_;
};
