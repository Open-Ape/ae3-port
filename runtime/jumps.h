#pragma once
// What stands at the PS2 address of each function of the game. Nothing else writes there.
//
// Every call of the game goes to the PS2 address of a function. Five bytes there lead on: a jump to the compiled function, or a call of the way out
// (call.h) if this program answers for the function or wants to see its calls. Mods put functions of their own in between. So each function has a
// row, from outside to inside:
//
//     what this program watches, the moments, the mods that go around it (highest first), the highest mod that takes its place, the game's function
//
// If two mods take the place of the same function, the lower one is not reached any more.
//
// Order: answer, watch, same_as and add as they come, then write_all once, then the rest. Everything on the thread of the game, which is also the one
// that starts it. A function that is not in the map is a std::runtime_error with a sentence; only add() has an answer for that.
#include "call.h"
#include "image.h"

#include <map>
#include <span>
#include <thread>
#include <vector>

namespace ae3 {

class Jumps {
public:
    // The map has to stay where it is. `closed`: functions that no mod may touch although nobody answers for them, by their American addresses. One
    // that this image does not have is passed over.
    explicit Jumps(const GameMap &map, std::span<const Address> closed = {});

    // This program does what the function did. The game's own one never runs, and mods cannot get at it.
    void answer(Address function, Entry entry);
    // The entry sees each call first and sets call.next = go_on(call.address()). There is room for one: the last one counts, also over answer().
    void watch(Address function, Entry entry);
    // A piece of assembly that does nothing but call another function: its jump leads to that one.
    void same_as(Address function, Address other);
    // Nobody answers and nobody watches: a call reaches the game's own function, or those of mods, without leaving the game. For whoever watches all
    // of these.
    bool is_free(Address function) const;

    struct Link {
        Address own;           // the function of the mod or an entry point of the port
        Address *next;         // where to write the address of what comes behind it, in the mod or the port. Null: it does not want to know
        bool replaces = false; // it takes the place of the function. Otherwise it goes around it
        int order = 0;         // -2 for the port, -1 for the moments, then the place of the mod in the list, 0 for the highest. The same twice: the first is outside
    };
    enum class Answer { yes, closed, not_here };
    Answer add(Address function, const Link &link); // counts from write_all() or renew() on. If the answer is not yes, nothing has changed

    // Writes everything. The pages must still be open. From then on the game can read and run them, and nobody can write them, through no view of the
    // memory.
    void write_all();

    Address go_on(Address function) const; // what comes behind the watch: the outermost function of a mod, or the game's own

    // Changes after write_all(). Only the thread that has made this object may ask for them, and that is the one on which all code of the game runs:
    // from an entry point, or before Kernel::run(). As long as it is in here it is not in the game, so it can never meet a jump that is only half
    // there. For every other thread they are a std::runtime_error, and nothing has changed. A menu in the window therefore leaves its wish where the
    // game's thread comes by, best where that reads the controllers: there the recorded buttons can name the field too, and a start with such a
    // change can be gone through again.
    void stop_watching(Address function);           // also from inside of the watch itself
    void renew(std::span<const Address> functions); // after add() and watch()

private:
    struct Place {
        Entry entry = nullptr;
        bool answered = false, closed = false;
        Address own = 0;   // the function of the game
        Address first = 0; // of the row behind the entry
        std::vector<Link> row;
    };
    Place &place_of(Address function);
    void refuse_other_threads() const;
    static void join(Place &place);
    static void write(Address function, const Place &place);

    const GameMap *map_;
    std::thread::id thread_ = std::this_thread::get_id(); // of the game
    std::map<Address, Place> places_; // only where something is special. All others have the plain jump to their function
};

} // namespace ae3
