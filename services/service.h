// What every service of the second processor stands on. The names of the services are in the folder's README.md; the class
// that joins them behind the contract (runtime/second_processor.h) is in processor.cpp.
#pragma once

#include "second_processor.h" // runtime/

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace services {

using Bytes = std::vector<std::uint8_t>;
using View = std::span<const std::uint8_t>;

inline constexpr std::uint64_t second = ae3::SecondProcessor::cycles_per_second;
inline constexpr std::uint64_t millisecond = second / 1000;
inline constexpr std::uint32_t sector_size = 2048;

class Heap; // heap.h
struct Timing; // timing.h

// The second processor as one of its services sees it.
class Board {
public:
    virtual ~Board() = default;

    [[nodiscard]] virtual std::uint64_t now() const = 0; // cycles
    // `what` happens when the clock gets there; at once is now(). Two things at the same cycle happen in the order in which
    // they were asked for. A service that is forgotten (a restart) takes its appointments with it.
    virtual void at(std::uint64_t cycle, std::function<void()> what) = 0;
    void after(std::uint64_t cycles, std::function<void()> what) { at(now() + cycles, std::move(what)); }

    // Memory of the second processor. The three views of it (0x00000000, 0x80000000, 0xA0000000) are the same bytes.
    // Throws std::out_of_range if it is not all there.
    [[nodiscard]] virtual std::span<std::uint8_t> memory(std::uint32_t address, std::uint32_t size) = 0;
    [[nodiscard]] virtual Heap& heap() = 0;

    // To the main processor, in this order. `number` is that of the call; a call is answered once, now or later.
    virtual void answer(std::uint32_t number, Bytes data) = 0;
    virtual void copy(std::uint32_t main_address, View data) = 0;
    virtual void command(std::uint32_t command, View packet) = 0; // the packet without its header of 16 bytes

    // From the main memory, for a service that fetches data by itself. Throws if the program does not have it.
    virtual void read_main(std::uint32_t main_address, std::span<std::uint8_t> to) = 0;

    [[nodiscard]] virtual ae3::Outside& outside() = 0;
    [[nodiscard]] virtual const Timing& timing() const = 0;
};

// A module's service: lives from the load of the module to the restart of the processor.
class Service {
public:
    virtual ~Service() = default;

    [[nodiscard]] virtual std::vector<std::uint32_t> servers() const { return {}; } // the numbers it is called by

    // `answer_size` is how much the caller has room for. The answer has the size of the original's, or that size if the
    // original's is longer; the board fills up with zeros or cuts. A function that is not there must call unknown().
    virtual void call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t answer_size, std::uint32_t number) {
        (void)sent; (void)answer_size; (void)number;
        unknown(server, function);
    }

    // A command from the main processor. `size` bytes for it lie at `data` in memory already; 0: it came without. False if
    // this service does not listen to it.
    virtual bool command(std::uint32_t command, View packet, std::uint32_t data, std::uint32_t size) {
        (void)command; (void)packet; (void)data; (void)size;
        return false;
    }

    [[noreturn]] static void unknown(std::uint32_t server, std::uint32_t function) { throw std::runtime_error(no_such(server, function)); }
    static std::string no_such(std::uint32_t server, std::uint32_t function) {
        std::ostringstream text;
        text << "second processor: service 0x" << std::hex << server << " has no function 0x" << function << " here";
        return text.str();
    }
};

// Little-endian values in a packet. What lies behind its end reads as 0, like the rest of a cleared buffer.
template <typename T>
[[nodiscard]] T get(View data, std::size_t offset) {
    T value{};
    if (offset < data.size()) std::memcpy(&value, data.data() + offset, std::min(sizeof(T), data.size() - offset));
    return value;
}
[[nodiscard]] inline std::uint32_t word(View data, std::size_t offset) { return get<std::uint32_t>(data, offset); }

template <typename T>
void put(std::span<std::uint8_t> data, std::size_t offset, T value) {
    if (offset + sizeof(T) > data.size()) throw std::out_of_range("services: write behind the end of a packet");
    std::memcpy(data.data() + offset, &value, sizeof(T));
}

// An answer of 32-bit words.
[[nodiscard]] inline Bytes words(std::initializer_list<std::uint32_t> values) {
    Bytes data(values.size() * 4);
    std::size_t offset = 0;
    for (const std::uint32_t value : values) {
        put(data, offset, value);
        offset += 4;
    }
    return data;
}

// The text in a packet up to its zero.
[[nodiscard]] inline std::string text(View data, std::size_t offset, std::size_t limit) {
    std::string result;
    for (std::size_t i = offset; i < data.size() && i < offset + limit && data[i] != 0; ++i) result += static_cast<char>(data[i]);
    return result;
}

} // namespace services
