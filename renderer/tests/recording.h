// A recorded picture: the files of one folder under pictures/<field>/.
#pragma once

#include "display.h"
#include "list.h"
#include "vector_programs.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

[[nodiscard]] std::vector<std::uint8_t> read_file(const std::filesystem::path& file, std::size_t size = 0);

// Numbers from a state.json. Not a general reader: it looks for "name" behind "section".
class StateFile {
public:
    explicit StateFile(const std::filesystem::path& folder);
    [[nodiscard]] std::uint64_t decimal(const char* section, const std::string& name, unsigned index = 0) const;
    [[nodiscard]] std::uint64_t hex(const char* section, const std::string& name, unsigned index = 0) const;
    [[nodiscard]] std::uint64_t field() const { return number("field", "", 0, 10); }
    [[nodiscard]] renderer::DisplayRegisters display() const;

private:
    [[nodiscard]] std::uint64_t number(const char* section, const std::string& name, unsigned index, int base) const;
    std::string text_;
};

// The folders of a recorded picture's lists in their order: kick0, kick1, ... Most pictures have two, some have six.
[[nodiscard]] std::vector<std::filesystem::path> list_folders(const std::filesystem::path& field);

// Everything one list start needs, set to the recorded state.
class Recording {
public:
    Recording(const std::filesystem::path& folder, renderer::Backend& backend);
    std::vector<std::uint32_t> run();
    // Another list with the state that the one before has left. For films, which change the memories in between.
    std::vector<std::uint32_t> run(const renderer::Kick& kick) { return list_.run(kick, memory_, scratchpad_, vu1_, packets_); }
    void run_packets(const renderer::Kick& kick) { list_.run_packets(kick, memory_, scratchpad_, packets_); }
    [[nodiscard]] const renderer::Kick& kick() const { return kick_; }
    [[nodiscard]] std::span<std::uint8_t> memory() { return memory_; }
    [[nodiscard]] std::span<std::uint8_t> scratchpad() { return scratchpad_; }
    [[nodiscard]] renderer::List& list() { return list_; }
    [[nodiscard]] renderer::Packets& packets() { return packets_; }

private:
    std::vector<std::uint8_t> memory_, scratchpad_;
    renderer::Kick kick_;
    std::uint32_t channel_ = 1; // of DMA
    renderer::List list_;
    renderer::Packets packets_;
    renderer::VectorPrograms vu1_;
};
