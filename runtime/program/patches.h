#pragma once
#include "image.h"

#include <filesystem>

namespace ae3 {

// For an image with mistakes that are known. The folder can hold corrected copies of functions, patches.elf, built like the image with the
// names f_ and PS2 address, and pieces that are missing in the image; and names.txt with lines "symbol of game.elf, PS2 address":
// private copies of a function that are not needed, because the game has it at this address. patches.elf is linked to 0x04800000, behind the room for mods.
// After load_image(), before Jumps::write_all().
//
// All of that is true for one release of the game alone. release.txt names it by its program, like SCES_536.42; without this file it is the American one.
// Does the running game belong to another release, nothing is changed: the log says so, and the answer is false.
bool patch(GameMap &map, const std::filesystem::path &folder);

} // namespace ae3
