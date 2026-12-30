#pragma once
// values.json: numbers of the game that a mod changes before the first instruction runs (docs/mods/FORMATS.md, "values.json").
//
// Called on the thread that starts the game. Nothing here throws because of a mod.
#include "image.h"
#include "mods/list.h"

#include <optional>
#include <string>
#include <vector>

namespace ae3::mods {

// Compares what a mod expects with the memory, which has to hold the program of the disc as load_program() has put it there, before anybody has
// changed something. Empty if all is right, or if the mod has no numbers. Otherwise the whole mod is left out: a wrong number, an address that this
// version of the game does not have, one where its code stands, a number of a calculation (GameMap::constants) or one that is not on the disc, a file
// that cannot be read. A successful comparison keeps this start's addresses, bytes and remarks with the mod.
std::optional<Misfit> look_at_values(const Mod &mod, const GameMap &map);
// The same if there is no game to compare with: only what is wrong in the file itself.
std::optional<Misfit> look_at_values(const Mod &mod);
// For makers: entries that nobody knows, each with its place. They are no mistake, but one of them can be a word with a wrong letter. At most ten.
std::vector<std::string> remarks_about_values(const Mod &mod);

// Writes the numbers of the mods that are on, the lowest mod first, so that the highest wins. Before the game runs. The log gets a line for each mod.
// Uses only what passed the comparison at start. Later file edits belong to the next start.
// For a list made directly, without selection, checks all its numbers before the first write.
void write_values(const List &list, const GameMap &map);

// The same number in two mods, for each number only the highest of them over each lower one. Needs no game.
std::vector<Win> wins_of_values(const List &list);

} // namespace ae3::mods
