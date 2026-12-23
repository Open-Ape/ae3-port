#pragma once
// The kernel calls of Sony's library, by the PS2 address of the small functions that make them. For the kernel, hardware and sif.
#include "image.h"

namespace ae3 {

void answer_kernel_calls(const GameMap &map); // before close_jumps()

} // namespace ae3
