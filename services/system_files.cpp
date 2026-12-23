#include "system_files.h"

#include <algorithm>
#include <stdexcept>

namespace services {
namespace {

enum Function : std::uint32_t { open = 0, close = 1, read = 2, init = 0xFF };
constexpr std::uint32_t result_came = 0x80000011; // the command

// A console sold in North America. The parts: version 1.60, region A, C for one that is sold and not lent to developers, and the date. The game only
// looks whether there is a T in the place of the C.
constexpr const char* console_version = "0160AC20010730\n";

constexpr std::uint32_t line = 64; // of the main processor's cache

} // namespace

void SystemFiles::result(View sent, std::uint32_t function, std::uint32_t value, View more) {
    // 0 semaphore, 4 where the result goes, 8 its size: as the caller has sent them. Then the result, and what the function has to say besides.
    Bytes data(20 + more.size());
    put(data, 0, word(sent, 0));
    put(data, 4, function);
    put(data, 8, word(sent, 4));
    put(data, 12, std::uint32_t{4});
    put(data, 16, value);
    std::ranges::copy(more, data.begin() + 20);
    board_.after(millisecond / 10, [this, data = std::move(data)] {
        board_.copy(buffer_, data);
        board_.command(result_came, {});
    });
}

void SystemFiles::call(std::uint32_t server, std::uint32_t function, View sent, std::uint32_t, std::uint32_t number) {
    switch (function) {
    case init: // two buffers of the library for results. The second word of the answer: how many this side uses. 2 would need its number in the header of the command
        buffer_ = word(sent, 0);
        return board_.answer(number, words({0x30303033, 1})); // "3000", the version of the library
    case open: { // 12 flags, 16 mode, 20 path
        const auto path = text(sent, 20, 0x400);
        if (path != "rom0:ROMVER") throw std::runtime_error("second processor: FILEIO is asked for the file " + path + ", which is not there yet");
        std::uint32_t handle = 2; // 0 and 1 are the two directions of the console's text
        while (open_.contains(handle)) ++handle;
        open_[handle] = {console_version};
        board_.answer(number, words({1}));
        return result(sent, function, handle);
    }
    case close: // 12 handle
        board_.answer(number, words({1}));
        return result(sent, function, open_.erase(word(sent, 12)) ? 0u : static_cast<std::uint32_t>(-9));
    case read: { // 12 handle, 16 target, 20 bytes
        board_.answer(number, words({1}));
        const auto found = open_.find(word(sent, 12));
        const auto target = word(sent, 16);
        // Behind the result: bytes at the begin and at the end, their addresses, and the bytes. What lies between goes directly.
        Bytes ends(16 + 2 * line);
        if (found == open_.end()) return result(sent, function, static_cast<std::uint32_t>(-9), ends);
        auto& file = found->second;
        const auto size = std::min<std::uint32_t>(word(sent, 20), static_cast<std::uint32_t>(file.content.size() - file.place));
        const View bytes(reinterpret_cast<const std::uint8_t*>(file.content.data()) + file.place, size);
        file.place += size;
        const auto first = std::min(size, (line - target % line) % line);
        const auto last = (size - first) % line;
        put(ends, 0, first), put(ends, 4, last), put(ends, 8, target), put(ends, 12, target + size - last);
        std::ranges::copy(bytes.first(first), ends.begin() + 16);
        std::ranges::copy(bytes.last(last), ends.begin() + 16 + line);
        if (size > first + last) board_.copy(target + first, bytes.subspan(first, size - first - last));
        return result(sent, function, size, ends);
    }
    default: unknown(server, function);
    }
}

} // namespace services
