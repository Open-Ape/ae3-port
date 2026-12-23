#pragma once
// The image of the disc, before the game begins: the player is asked for it if nobody has named one or if it is not where it was, and the answer is
// written into the settings file. Whoever starts the program with --disc, as the launcher does, is told what is wrong with the file and is not asked.
namespace ae3 {

struct Options;

bool have_disc(Options &options); // false: the player does not want to choose one now. std::runtime_error with a sentence

} // namespace ae3
