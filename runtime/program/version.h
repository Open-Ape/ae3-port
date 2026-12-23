#pragma once
// Which version of the port this is, and where its source is. The number stands in version.txt at the top of the repository.
#include <string>

namespace ae3 {

extern const std::string version; // 0.1.0
extern const std::string source;  // the page with the source of this version

// The number that the linker gives to the program and to its file of symbols. With it, tools/release.py finds the right symbols for the log of a stranger.
std::string build_number();

std::string about_this_program(); // all of it in one line, for the top of the log and for --version

} // namespace ae3
