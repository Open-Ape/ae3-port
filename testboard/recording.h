#pragma once
// Recordings of single calls in the running original: a folder with pages.bin and pages.idx (4 KB blocks under the hash of
// their content) and captures/<FUNCTION>_<session>_<n>.json. A recording has all registers and the whole memory at the start
// of the call, every call that the function made with the registers before and after it and the memory it changed, and the
// registers and the changed memory at the end.
#include "memory.h"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace board {

using ae3::Address;

struct Quad {
    std::uint64_t low = 0, high = 0;
};

// The registers that matter here
struct Registers {
    Quad general[32];
    std::uint32_t real[32]; // FPU, as bits
    Quad vector[32];        // VU0
    Quad accumulator, random;
    std::uint32_t integer[16]; // VU0
    std::uint32_t quotient, clip, shift, fpu_accumulator;
    std::uint64_t lo[2], hi[2];
};

struct Change {
    Address start;
    std::vector<std::uint8_t> bytes;
    Address end() const { return start + static_cast<Address>(bytes.size()); }
};

struct Call {
    Address source, target; // the instruction that called, the function
    Address stack;          // sp at the call
    Registers before, after;
    std::vector<Change> changes;
};

struct Recording {
    Address function, end; // where its code lies
    Address stack;         // sp at the start
    std::vector<std::uint32_t> pages;     // number of the block for each 4 KB of main memory
    std::array<std::uint32_t, 4> scratch; // and of the scratchpad
    Registers before, after;
    std::vector<Call> calls;
    std::vector<Change> changes; // from start to end, those of the calls included
};

// The name of a page of 4 KB in the store: 128 bits, as the recorder calculates them
std::array<std::uint64_t, 2> page_hash(const std::uint8_t *page);

class Store {
public:
    explicit Store(const std::filesystem::path &folder);
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;

    std::vector<std::string> names() const; // file names of all recordings, by function
    Recording read(const std::string &name) const;
    const std::uint8_t *block(std::uint32_t number) const { return blocks_ + std::size_t{number} * 4096; }

private:
    using Hash = std::array<std::uint64_t, 2>;
    struct Hasher {
        std::size_t operator()(const Hash &h) const { return h[0]; }
    };
    std::uint32_t find(const Hash &hash) const;

    std::filesystem::path folder_;
    struct Place {
        std::uint32_t block;
        mutable bool checked = false; // has the block the content that belongs to the hash?
    };
    std::unordered_map<Hash, Place, Hasher> index_;
    const std::uint8_t *blocks_ = nullptr;
    std::uint32_t block_count_ = 0;
};

} // namespace board
