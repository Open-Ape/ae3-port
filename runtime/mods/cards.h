#pragma once
// The folder with the saves of a start with mods, and the copies of the normal saves (docs/mods/FORMATS.md, "Saves"). Nothing is ever brought back
// from here: that is the player's decision, and the launcher does it for him.
//
//     cards                 the normal saves
//     cards with mods       those of mods that keep them apart: one folder for all of these mods
//     cards before mods     copies of the normal ones, each in a folder named by its date
//
// The other two lie beside the normal folder and have its name with these words behind it. Called on the thread that starts the game.
#include "mods/list.h"

#include <filesystem>
#include <string>

namespace ae3::mods {

std::filesystem::path cards_with_mods(const std::filesystem::path &cards);
std::filesystem::path cards_before_mods(const std::filesystem::path &cards);

// The folder that this start uses: the one with mods if a mod of the list keeps its saves apart, otherwise the normal one. An empty path stays empty:
// there is no card. Throws std::runtime_error if a modded start cannot use the saves safely, including when going on from a recording.
std::filesystem::path cards_for(const List &list, const std::filesystem::path &cards);

// Copies the normal saves before mods that are more than `look` come near them. There is nothing to do if the list keeps its saves apart, if there is
// a copy and these mods have had these saves in their hands already, if the newest copy has the same contents, or if nobody has saved yet. The newest
// ten copies stay, and always the very first.
//
// `as_last_time`: the last start had the same mods, and the normal saves are as it has left them (EarlierStart::fits). With the mods alone, a start
// could go without a copy after one that kept its saves apart, or after somebody has played without mods.
//
// Empty if all is well. Otherwise a sentence for the player that says why there could be no copy: then this start goes without mods. There is a whole
// copy or none, whatever happens in between.
std::string copy_before_mods(const List &list, const std::filesystem::path &cards, bool as_last_time);

// Whether this is the first start with saves of their own, and there are normal ones that they could begin with. Then the player is asked. Open-Ape asks
// the same before it starts the port, and makes the folder: so nobody is asked twice.
// An unreadable folder must not be mistaken for an empty card. On error, problem explains why mods must stay off this time.
bool could_begin_with_a_copy(const List &list, const std::filesystem::path &cards, std::string &problem);
// Begins them with a copy of the normal ones. Empty if all is well. Otherwise a sentence for the player, and there is no folder.
std::string begin_with_a_copy(const std::filesystem::path &cards);

} // namespace ae3::mods
