// How long the drive, the card and the pads take. How often the original looks again is in disc.cpp and file3_streams.cpp. The
// order within one service does not depend on these numbers. What a busy drive answers, and how FILE3 cuts a read, does.
#pragma once

#include "service.h"

#include <algorithm>
#include <string_view>

namespace services {

struct Timing {
    // False: everything is done at the earliest cycle that the original's order allows. For tests and fast loading.
    bool like_the_console = true;
    // Selected archive files can be ready without waiting for a virtual DVD seek.
    bool (*quick_file)(std::string_view name) = nullptr;

    // DVD. ECMA-267 gives 26,156,250 channel bits a second and 38,688 of them for a sector at 1x: 676 sectors. The
    // PlayStation 2's drive reads data DVDs at 4x.
    std::uint64_t sector = second / (676 * 4);
    std::uint64_t rotation_wait = 11 * millisecond / 2; // half a turn: 4x at the inner edge is about 5,500 turns a minute
    std::uint64_t shortest_seek = 20 * millisecond;     // plain model: a line from here ...
    std::uint64_t longest_seek = 200 * millisecond;     // ... to here, over the whole disc
    std::uint32_t sectors_without_seek = 16;            // this far ahead the drive just reads on
    std::uint32_t whole_disc = 2'295'104;               // sectors of a DVD-5

    // The pads are asked once in this time, and FILE3 looks for its registers. This is a field of an American or Japanese
    // console; for a European one the program puts a fiftieth of a second here.
    std::uint64_t picture = second * 1001 / 60000;
    std::uint64_t card_sector = 3 * millisecond;   // 512 bytes with their check bytes, there and back
    std::uint64_t card_command = millisecond;

    // From the end of one read to the end of the next.
    [[nodiscard]] std::uint64_t disc_read(std::uint32_t head, std::uint32_t first, std::uint32_t count) const {
        if (!like_the_console) return 1;
        const std::uint64_t reading = sector * count;
        if (first >= head && first - head <= sectors_without_seek) return sector * (first - head) + reading;
        const std::uint64_t distance = first > head ? first - head : head - first;
        const std::uint64_t way = std::min<std::uint64_t>(distance, whole_disc);
        return shortest_seek + (longest_seek - shortest_seek) * way / whole_disc + rotation_wait + reading;
    }
    [[nodiscard]] std::uint64_t card(std::uint32_t bytes) const {
        return like_the_console ? card_command + card_sector * ((bytes + 511) / 512) : 1;
    }
};

} // namespace services
