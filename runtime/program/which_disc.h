#pragma once
// Which disc an image is of. The port runs one version of the game; every other file that a player may choose gets a sentence that says what it is.
#include <filesystem>
#include <string>

namespace ae3 {

// Empty if this is the image that the port needs, as far as its size and the program on it tell: that takes a few hundredths of a second, and the whole
// file would take minutes. Otherwise what it is instead, and what to do.
std::string why_not_this_disc(const std::filesystem::path &file);

} // namespace ae3
