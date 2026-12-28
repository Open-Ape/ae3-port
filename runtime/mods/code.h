#pragma once
// The program code of mods: loads it, puts its functions into the rows of the game's (jumps.h), and says afterwards which mod a stop has to do with.
//
// Nobody can say here that code is safe. It is a program, and can do on this PC whatever the player can do. So nothing of it runs before the player has
// allowed it.
#include "faults.h"
#include "image.h"
#include "jumps.h"
#include "mods/keep.h"
#include "mods/list.h"
#include "second_processor.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ae3::mods {

// Whether the code of a mod can run with this image, without running it and without changing anything. Empty if it can, or if there is none. Otherwise the
// whole mod is left out: made for another version of the port (needs.json), a name that nobody has, a function that is closed for mods (kernel_calls.h), a
// damaged file. needs.json lies beside Mod::objects: a folder for the version that runs has one of its own, and the other one says nothing about it.
// After load_image(). Never throws because of a mod. On the thread that starts the game.
std::optional<Misfit> look_at_code(const Mod &mod, const GameMap &map);

// Functions that two mods replace, so that the lower one is not reached. After load_image().
std::vector<Win> wins_of_code(const List &list, const GameMap &map);

class Code {
public:
    // Loads the code of the mods that are on. All of them have been looked at. Nothing runs yet. If there is no room for the code of a mod, it is left out
    // now. `begins` gets the id of each mod before anybody looks into its files. On the thread that starts the game.
    //
    // `moments` is the file moments.o beside game.elf, made from game/mods. It calls ae3_on_step and the others, so it is loaded if there is any code. It is
    // also loaded if a `play` mod uses the normal saves: then its variable ae3_guards_best_times is set to 1, and the best times in these
    // saves stay as they were.
    //
    // Behind the calls of all mods for `saved` comes one of this program, which is keep.write() with the slot: a mod learns the slot there, and what it gives
    // for it belongs to this very save.
    //
    // `list`, `map` and `keep` have to stay where they are. `start`: what the console's clock shows at the start (services.h).
    Code(List &list, GameMap &map, Keep &keep, const DateTime &start, const std::filesystem::path &moments,
         const std::function<void(std::string_view mod)> &begins);
    ~Code();
    Code(Code &&) noexcept;
    Code &operator=(Code &&) noexcept;

    // What ae3_has_file() answers for a path as in the folder files. Without this nothing is there. Before the game begins.
    void knows_files(std::function<bool(std::string_view path)> has_file);

    // Adds their functions to the rows, with a line in the log for each. Before Jumps::write_all().
    void connect(Jumps &jumps) const;

    // Which mod a stop has to do with. `sure`: the game was in its code, or it has given up itself. Otherwise the game had only come there through one of its
    // functions.
    struct Blame {
        std::string mod; // its id
        bool sure = false;
    };
    std::optional<Blame> blame(const Fault &fault) const; // on the thread that gets the fault

private:
    struct Parts;
    std::unique_ptr<Parts> parts_;
};

} // namespace ae3::mods
