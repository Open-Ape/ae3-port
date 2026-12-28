#pragma once
// The fixed address space of the running program (docs/ARCHITECTURE.md, section 3).
//
// claim_address_space() has to be the first line of main(): later, a heap or a library could already lie in the way.
#include <cstdint>
#include <string>

namespace ae3 {

using Address = std::uint32_t; // an address of the game: 4 bytes, also inside this 64-bit program

struct Range {
    Address start, end; // end does not belong to it
    constexpr std::uint32_t size() const { return end - start; }
    constexpr bool contains(std::uint64_t address) const { return address >= start && address < end; }
};

inline constexpr Range null_range{0, 0x00010000};         // never mapped; reads give 0, writes do nothing (faults.h)
inline constexpr Range ram{0x00100000, 0x02000000};       // main memory
inline constexpr Range ram_second{0x20100000, 0x22000000}; // the same memory: the uncached views of the PS2
inline constexpr Range ram_third{0x30100000, 0x32000000};
inline constexpr Range scratchpad{0x70000000, 0x70004000};
inline constexpr Range image_range{0x03000000, 0x05000000}; // the compiled game
inline constexpr Range stack_range{0x05000000, 0x06000000}; // stacks of the game's threads
inline constexpr Range entry_range{0x06000000, 0x06100000}; // where game code enters the runtime

template <class T = std::uint8_t> T *at(std::uint64_t address)
{
    return reinterpret_cast<T *>(static_cast<std::uintptr_t>(address));
}

// Takes all ranges. If Windows has already put something into one of them, the program is started once more with the ranges
// reserved before its first instruction; this call then waits for that process and ends with its result. If that fails
// too, the program ends with one sentence that says what is in the way. Under Wine (Linux) there is one more try before that sentence,
// with the program file that tools/for_wine.py has made: <this program>-wine.exe.
void claim_address_space();
void on_no_space(void (*handler)(const std::string &sentence)); // before it: gets that sentence too, for a program without a place to print it

// Makes pages of a range usable, or changes what may be done with them.
enum class Access { none, read, read_write, execute };
void commit(Range pages, Access access);
void protect(Range pages, Access access);

// Starts a command with the ranges reserved in the new process before it runs. in, out and error are handles or null.
struct Process {
    void *handle = nullptr;
    std::uint32_t id = 0;
};
Process start_reserved(const std::wstring &command, void *in, void *out, void *error, std::uint32_t priority);

} // namespace ae3
