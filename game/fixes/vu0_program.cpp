// The programs of the vector unit VU0, as the game's own code starts them (vcallms): game/ee/asm2cpp.py makes calls of
// vu0_program() from these instructions, game/vu/ has the programs.
#include "vu.h"

extern "C" [[noreturn]] void runtime_missing(const char *name); // the runtime stops the program with this text

namespace vu {
void stop(const char *, const char *, uint32_t) { runtime_missing("a program of VU0 at an unknown address"); }
}

extern "C" void vu0_program(uint32_t address) { vu::vu0_call(address); }
