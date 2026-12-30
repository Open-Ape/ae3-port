#pragma once
// What happens when game code does something that is not possible here.
//
// A wrong access ends the call into the game and is reported once and completely: wrong addresses, jumps into data, instructions
// that must not be reached, missing pieces, failed services. Three kinds go on in a player's game (common/oddities.h):
//
//   below 0x00080000        A null pointer. Reads give 0 and writes do nothing. That is kinder than the console: in the table of
//                           memory pages that Sony's library brings along (InitTLB32MB, 0043F638) a program has nothing there, so
//                           the access should end in the kernel's handler for exceptions. That the table in use is the same one is
//                           very likely, not proven. So such a line in the log means that the port has left the way of the original.
//   0x00080000 to 0x000FFFFF  Memory of the console below the program, in all three views. Handled the same way; what the console has
//                           there is not known.
//   16 bytes at an address  The console's lq and sq ignore the lowest four bits, and so does this. For four smaller accesses that the
//   that is no multiple     compiler has joined to one of 16 bytes this would be wrong; tools/gamebuild can build images in which
//   of 16                   neither happens.
//
// The code of mods (mods/code.h) lies in the same range as that of the game. All of this counts for it as well, and the report names the mod and its function.
#include "call.h"
#include "image.h"

#include <string>
#include <utility>
#include <vector>

namespace ae3 {

struct Fault {
    enum class Kind { read, write, jump, instruction, missing_piece, interrupted, service }; // service: a function of ours failed
    Kind kind;
    std::uint64_t address; // what was read, written or jumped to
    std::string sentence;  // what happened, without the place
    std::string report;    // everything: place, registers, the functions on the stack
    // The same for GameMap::containing(), so that mods/code.h can say whose code it was: addresses in the image, or in the code of a mod.
    Address place = 0; // of the instruction, or within the call that has not ended well. 0: not known
    struct Call {
        Address place = 0;    // within the call that is not finished
        Address function = 0; // the function of the game that it went to, by its address in the game's memory. 0: through a pointer, or to another one
    };
    std::vector<Call> stack; // the last call first. After a jump out of an unknown place, the function that was called last stands in front of them, as a place:
                             // it did that, or one that it ends with a jump to
};

// Starts to watch. The map has to stay where it is.
void watch_faults(const GameMap &map);

// What happens with a fault. Without this, the report is printed and the program ends with 3. If the handler returns,
// call_game() returns false.
void on_fault(void (*handler)(const Fault &));

// A mistake of this program itself, outside of the game's code, ends it. This gets the sentence about it before that, on a thread of its own. The sentence also
// says whose call was being answered: the game, or a mod, can have passed a wrong address.
void on_own_fault(void (*handler)(const std::string &sentence, unsigned long thread)); // `thread`: the one with the mistake

// For functions behind an entry point: ends the call into the game with this sentence, as a fault of the function that called.
void stop_game(GameCall &call, Fault::Kind kind, const std::string &sentence);

// The functions on the stack above a call that came out of the game, one line each, the last one first.
std::string functions_on_stack(const GameCall &call);

// An access to an address between 0x10000000 and 0x1FFFFFFF, where the PS2 has its hardware, enters this function instead of ending
// the call into the game. integers[0] and [1] are the addresses of struct Interrupted and of its 16 vector registers; the function
// carries the instruction out and moves rip behind it (instruction.h).
void on_hardware(Entry function);
inline bool is_hardware(std::uint64_t address) // also through the views of the PS2's kernel, 0x90000000 and 0xB0000000
{
    return address >> 28 == 1 || address >> 28 == 9 || address >> 28 == 0xB;
}
struct HardwareAccess {
    Address address; // between 0x10000000 and 0x1FFFFFFF
    bool writes;
};
HardwareAccess hardware_access(); // the one that led there; the address is 0 if the game was interrupted for another reason
void stop_interrupted(GameCall &call, Fault::Kind kind, const std::string &sentence); // stop_game() for that function

// From another thread: ends the call into the game that the given thread (a handle) is busy with. False if the thread is not in
// game code at this moment; then the call ends as soon as it comes to an entry point or a null pointer.
bool interrupt_game(void *thread, std::string sentence);

std::uint64_t null_use_count(); // accesses to addresses where the game has no memory, so far
void allow_null_pointers();     // also in the strict way: for the test board, which only wants to know whether there were any

// The function of the game that is at work, and who has called it, for a line in the log (Oddities::Where). Nothing on a thread that is not the game's.
std::pair<std::string, std::string> place_in_game();

// For people: what would be at an address of the PS2 that this program does not have.
const char *what_is_at(std::uint64_t address);

// For call.cpp
void report_pending_fault();
void interrupt_if_wanted(GameCall &call);
void forget_interruption();

} // namespace ae3
