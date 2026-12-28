// Folders with made-up pictures, for the tests of what mods put in the place of the game's textures.
#pragma once

#include "bytes.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <set>
#include <string>
#include <vector>

using Bytes = std::vector<std::uint8_t>;

class Folder { // of files for one test
public:
    Folder() {
        static int count = 0;
        path = std::filesystem::temp_directory_path() /
               ("ae3-replacements-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(++count));
        std::filesystem::create_directories(path);
    }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path put(const std::string& name, const Bytes& bytes) const {
        const auto file = path / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return file;
    }
    [[nodiscard]] std::set<std::string> files() const {
        std::set<std::string> all;
        for (const auto& f : std::filesystem::recursive_directory_iterator(path))
            if (f.is_regular_file()) all.insert(f.path().lexically_relative(path).generic_string());
        return all;
    }
    std::filesystem::path path;
};

[[nodiscard]] inline std::string problem_of(const std::function<void()>& work) {
    try {
        work();
    } catch (const std::exception& problem) {
        return problem.what();
    }
    return {};
}

[[nodiscard]] inline Bytes noise(std::size_t size, unsigned seed, unsigned below = 256) {
    std::mt19937 random(seed);
    Bytes bytes(size);
    for (auto& b : bytes) b = static_cast<std::uint8_t>(random() % below);
    return bytes;
}

// A DDS file. `kind`: the four letters of the packing, or DX10, and then `format` is its number
[[nodiscard]] inline Bytes dds(std::uint32_t width, std::uint32_t height, std::uint32_t sizes, const std::string& kind, std::uint32_t format, const Bytes& blocks) {
    Bytes file(128);
    const auto put = [&](std::size_t at, std::uint32_t value) { renderer::store(file.data() + at, value); };
    std::copy_n("DDS ", 4, file.begin());
    put(4, 124), put(8, 0x1007 | (sizes > 1 ? 0x20000 : 0)), put(12, height), put(16, width), put(28, sizes), put(76, 32), put(80, 4), put(108, 0x1000);
    std::copy_n(kind.begin(), 4, file.begin() + 84);
    if (kind == "DX10") {
        file.resize(148);
        put(128, format), put(132, 3), put(140, 1);
    }
    file.insert(file.end(), blocks.begin(), blocks.end());
    return file;
}
