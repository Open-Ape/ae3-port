#pragma once
// For tests: which functions of the game were called at least once. Every function is watched until its first call. That call writes a line into a file,
// and from then on the usual jump stands at the function's PS2 address, so the count costs nothing afterwards and changes nothing for the game.
// tools/coverage.py joins the files of many runs and says what never ran.
//
//     # ae3 coverage 1
//     answered 00435AF0      the program answers for this function: the game's own code for it never runs
//     1834 0012AB40          its first call was in this field
#include "image.h"

#include <filesystem>

namespace ae3 {

void watch_first_calls(const GameMap &map, const std::filesystem::path &file); // after all other jumps are written
void keep_watched_jumps_open(const GameMap &map);                              // after close_jumps

} // namespace ae3
