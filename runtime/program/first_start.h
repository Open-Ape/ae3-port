#pragma once
// The image of the disc, before the game begins: the player is asked for it if nobody has named one or if it is not where it was, and the answer is
// written into the settings file. Whoever starts the program with --disc, as the launcher does, is told what is wrong with the file and is not asked.
namespace ae3 {

struct Options;
class DiscImage;
class JapaneseDisc;

bool have_disc(Options &options); // false: the player does not want to choose one now. std::runtime_error with a sentence

// Both an actual start and --check-mods may need the second disc. The images must live as long as the requests.
void let_mods_ask(Options &options, JapaneseDisc &japanese_disc, DiscImage *disc);
int check_mods(Options options); // answers --check-mods even if no disc was given

} // namespace ae3
