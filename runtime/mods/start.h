#pragma once
// mods/start.txt: how the last start went, if a mod was on in it, and what the port does because of that (docs/mods/FORMATS.md, "start.txt"). The port alone
// writes the file, and only if somebody plays. The launcher reads it.
#include "mods/list.h"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace ae3::mods {

struct LastStart {
    enum class State { none, begins, loads, loaded, runs, ended, stopped };
    State state = State::none; // the last line. none: there is no such file, or it cannot be understood
    std::string mod;           // behind `loads` and `stopped`. Empty: nobody knows
    bool was_loaded = false;   // it had come to `loaded`. With `stopped` and a mod: it stopped in the mod, and otherwise while it was being loaded
    bool ran = false;          // it had come to `runs`
    int bad_starts = 0;        // so many in a row, this one included, have neither come to `runs` nor to `ended`
};
LastStart read_last_start(const std::filesystem::path &file); // never throws

// What to do before the mods of this start are read. `wish` says where the names of the mods stand; nothing else of them is read here.
struct Advice {
    enum class Kind {
        start,
        ask,         // Yes is the careful answer, and the one that Enter gives
        without_mods // say it, and do it
    } kind = Kind::start;
    std::string without;  // ask: the id of the mod to leave out. Empty: all of them
    std::string sentence; // the question, or what to say
    bool other_saves = false; // whoever does that gets his normal saves, and with the mod he would have had those with mods
};
Advice advice_after(const LastStart &last, const Wish &wish);

// The file of this start. Every line is on the disk before the call returns, so that it is there whatever happens next. If it cannot be written, the log says
// so once, and the game goes on. After ended() or stopped() nothing is written any more.
//
// loads() and loaded() come from the thread that starts the game, runs() from the one that watches it, ended() and stopped() from any.
class StartFile {
public:
    StartFile() = default; // writes nothing: nobody plays
    // Begins the file anew, with the lines up to `begins`. `last` is what was in it before. Is no mod on, the old file goes and there is no new one: then
    // nobody can take what happened in an earlier start for what happens in this one.
    StartFile(const std::filesystem::path &file, const LastStart &last, const List &list, const std::string &port_version);

    void loads(std::string_view mod);   // somebody looks into its files now
    void loaded();                      // all of them are loaded, and the game begins
    void runs();                        // ten seconds of pictures. Only the first call counts
    void ended();                       // as the player wanted it
    void stopped(std::string_view mod); // by itself. Empty: nobody knows whether a mod has to do with it. Straight behind loads() it was that one

private:
    struct Parts;
    std::shared_ptr<Parts> parts_; // null: nothing is written
};

} // namespace ae3::mods
