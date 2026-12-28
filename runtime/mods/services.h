#pragma once
// What this program does for the code of mods: the functions ae3_log, ae3_setting and so on, which are declared and described in
// tools/modkit/include/ae3_mod.h. Only code.cpp uses this.
//
// Each is an entry point (call.h). It is made only for a name that an object asks for, and for each mod anew, so that it knows who asks. None of them costs
// the console any time. So a loop that waits and calls one of them never ends: it leaves the game each time, and loops.h cannot follow it. ae3_mod.h says that
// to the makers.
//
// Whatever a mod passes is looked at before it is used. A name, a key or a number that nobody knows gives the answer that ae3_mod.h promises for it, and mostly
// a line in the log. With a wrong place for bytes the mod would go on with wrong ones, so that ends the game with a sentence, as a wrong pointer in its own code
// does.
//
// The functions here are called on the thread that starts the game, the entry points on the thread of the game, which is the same one.
#include "image.h"
#include "jumps.h"
#include "mods/keep.h"
#include "mods/list.h"
#include "second_processor.h"

#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace ae3::mods {

bool is_service(std::string_view name); // whether this version of the port has it

// Shared by all mods of this start. The first request for more room goes around I3dRender_beginFrame.
struct DrawingRoom {
    Jumps *calls = nullptr;
    Address renderer = 0; // where the game keeps its I3dRender pointer
    Address next = 0;     // what comes behind the port in the row of calls (jumps.h)
};

struct Around { // everything has to stay where it is as long as the game runs
    const List &list;
    const GameMap &map;
    Keep &keep;
    // What the console's clock shows at the start. It is another one in every new start, and the same when a start is gone through again. So the numbers of
    // ae3_random() come from it and from the id of the mod, and from nothing else.
    DateTime start;
    Address &free; // in mods_range, behind the code of all mods and moments.o: ae3_memory() takes from here
    const std::function<bool(std::string_view path)> *has_file = nullptr; // for ae3_has_file(). It can be empty until the game begins
    DrawingRoom *drawing = nullptr;
};

struct Asker; // one mod, and what the port remembers for it: how many lines it has in the log, where its row of random numbers stands
std::shared_ptr<Asker> asker_for(const Mod &mod, const Around &around);

// The address that this name stands for in the code of this mod. Empty: this version of the port does not have it. `exact`: the code that asks has the exact
// form. A long has 64 bits there, as on the console, and 32 in the usual form, which ae3_log() has to know. Otherwise both forms call these functions alike.
std::optional<Address> make_service(std::string_view name, bool exact, const std::shared_ptr<Asker> &asker);

} // namespace ae3::mods
