#pragma once
// Whether the mods fit the game that is there. For a start, and for --check-mods (docs/mods/FORMATS.md, "--check-mods"): the launcher shows what that prints
// and has no rules of its own. On the thread that starts the game.
#include "image.h"
#include "mods/list.h"

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace ae3::mods {

// Looks at the numbers and the code of each mod that is on, and leaves out those that do not fit, and at last the lower one of two that do not go together.
// The image has to be loaded, and the program of the disc has to be in the memory as it was. `begins` gets the id of each mod before anybody looks into its
// files. Never throws because of a mod.
void check_against_game(List &list, const GameMap &map, const std::function<void(std::string_view mod)> &begins);

// What --check-mods prints: every mod that is there, also those that are off, each looked at as if it were on. Wish::single comes first, and its code counts
// as allowed. No code of a mod runs, and nothing of a mod or of the player is changed.
// `form`: "json", one object in each line, or "text", for a person. `cards`: the folder with the normal saves. `map`: as above, or null if there is no game
// for the disc, or no disc: then nobody looks whether numbers and code fit. Wish::release says which disc it is. Never throws because of a mod.
std::string check_mods(const Wish &wish, std::string_view form, const std::filesystem::path &cards, const GameMap *map);

} // namespace ae3::mods
