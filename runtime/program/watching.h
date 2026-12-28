#pragma once
// The original program's entry points, and the calls that the port observes while it runs.
#include "kernel.h"

namespace ae3 {
class Jumps;
struct Options;
namespace watching {

void find_places(const GameMap &game); // before loading the image
void install(Jumps &calls, const Options &options, bool pal); // before the mods add their own calls
constexpr std::uint32_t stack_size = 0x60000;
std::vector<Kernel::Step> start_up();

bool at_title();
std::string area(); // the drawing thread asks when it writes a texture
void tell_last_calls(); // after a fault, with --watch all

} // namespace watching
} // namespace ae3
