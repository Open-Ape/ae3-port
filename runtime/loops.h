#pragma once
// Loops in the game that wait for a variable which only an interrupt changes, for example `while (!done) ;`. Nothing in them leads
// out of the game, so nobody could ever change the variable. They are broken into from outside.
//
// A run has to be repeatable, so it may not matter when that happens. A second thread only notices that the game has not left its
// code for some time. Then the loop is followed step by step: if all registers come back to the same values at the same place, and
// nothing was written to memory in between, it can never end by itself. Only such a loop is interrupted, and the console's time
// goes to the next event. A long calculation is left alone. The interruption always comes at the same instruction of the loop, wherever
// the second thread has found it: what the game has on its stack then is the same in every run.
#include "call.h"

#include <cstdint>
#include <string>
#include <vector>

struct _CONTEXT;

namespace ae3 {

// Starts to watch the thread that calls this. `function` is behind the entry point of on_hardware(); hardware_access().address is
// 0 for it when it was called because of a loop.
void watch_loops();
void stop_watching_loops();

// For call.cpp and faults.cpp
extern volatile std::uint64_t crossings;         // ways out of the game so far
enum class LoopStep { not_ours, go_on, waits };  // what a single step means
LoopStep follow_loop(_CONTEXT &registers);
void forget_loop(_CONTEXT &registers);           // something else happened
void follow_again(Interrupted &registers);       // once more, right after the interruption

struct Loop {
    Address place; // in the image, or in the code of a mod
    std::uint64_t count;
};
std::vector<Loop> loops(); // that have been interrupted, by their place
struct LoopCost {
    std::uint64_t looks = 0, steps = 0; // into the game's code, and instructions that were followed one by one
};
LoopCost cost_of_loops();
std::uint64_t writes_on_the_way(); // that were seen while following: if it is the same as at the last interruption, the loop has not ended in between

} // namespace ae3
