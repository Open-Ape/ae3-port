// Which picture in the GS's memory the television shows.
#pragma once

#include "memory.h"

#include <cstdint>
#include <vector>

namespace renderer {

// The display registers. The GS has two output circuits; the game shows the same picture on both,
// one line apart.
struct DisplayRegisters {
    std::uint64_t pmode = 0, smode2 = 0, dispfb1 = 0, display1 = 0, dispfb2 = 0, display2 = 0;
    bool pal = false; // for a European television, where the middle lies elsewhere
};

struct Display {
    Area picture;
    bool interlaced = false; // a field shows every second line of the picture
    bool second_field = false; // the odd ones. Whoever shows the picture sets it; only Direct3D11 after woven_film() looks at it
    // The options of the game can move the picture on the television: by so many columns to the right and lines down.
    float right = 0, down = 0;
};

// The game only ever shows one picture. Of two that are mixed this gives the first one, and none that has no colours; both
// are an oddity (common/oddities.h).
[[nodiscard]] Display decode_display(const DisplayRegisters&);

struct Image {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
};

// What a field shows, at full height: each line of an interlaced field twice.
[[nodiscard]] Image show(const Memory&, const Display&, bool odd_field);

} // namespace renderer
