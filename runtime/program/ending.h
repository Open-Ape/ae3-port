#pragma once
// What must survive a failed start as well as the game. The watchdog and the game can report a stop at the same time.
#include "mods/start.h"

#include <atomic>

namespace platform {
class Pads;
class Speaker;
}

namespace ae3 {

class GameMap;
struct Options;
class Screen;
struct Fault;
namespace mods { class Code; }

struct Ending {
    const Options *options = nullptr; // absent until they could be read
    Screen *window = nullptr;         // while the game runs
    mods::StartFile start_file;
    bool has_start_file = false;      // somebody plays, and with the mods of the list
    bool because_of_mods = true;      // if this start fails now, a mod can be the reason
    std::atomic<bool> game_runs{false};

    template <class Action> void with_mods(Action action)
    {
        because_of_mods = true;
        action();
        because_of_mods = false;
    }

    void tell_the_end(const std::string &sentence);
    void fault(const Fault &fault, const mods::List &list_of_mods, const mods::Code *code_of_mods);
    void stop_after(double seconds);
    double patience(); // for the watchdog
    void report(const GameMap &map, const platform::Speaker *speaker, const platform::Pads *pads) const;
    int finish(bool ended);

private:
    std::string about_the_mod_in(const Fault &fault, const mods::List &list_of_mods, const mods::Code *code_of_mods);
    std::atomic<bool> failed{false}, closing{false}, closed_while_waiting{false};
    std::atomic<const char *> stopped_in{""}; // the id stays where it is once the game runs
    std::string reason;
};

} // namespace ae3
