#pragma once
// The kernel calls of Sony's library, by the PS2 address of the small functions that make them. For the kernel, hardware and sif.
#include "jumps.h"

#include <vector>

namespace ae3 {

void answer_kernel_calls(const GameMap &map, Jumps &jumps); // before Jumps::write_all()

// The functions of the game that mods can neither go around nor replace, by their American addresses, sorted: those that this program answers itself,
// the first and the last code of the whole program, and a loop that waits (loops.h). The kit has a copy for makers, tools/modkit/closed.txt, which a
// test compares.
std::vector<Address> closed_for_mods();

} // namespace ae3
