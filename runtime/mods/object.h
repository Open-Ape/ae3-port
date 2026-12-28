#pragma once
// The object files of one mod, as clang or the kit has made them: ELF, x86-64 with 32-bit pointers, relocatable. They come from a stranger, so every offset,
// size and index is compared with the size of the file before it is used, and whatever is wrong is an Unfit with a sentence. That says nothing about what
// the code does once it runs. Only code.cpp uses this, on the thread that starts the game.
#include "image.h"
#include "memory.h"
#include "mods/list.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ae3::mods {

// A function of the game that a mod goes around or replaces. In the usual form these stand in the section ae3_rows. In the exact form their names say it, as
// tools/gamebuild/alone.py makes them: the object defines f_X, with the address X in the version that it is for, and it asks for ae3_next_func_Y, with the
// American address Y, if the mod goes around the function. If it never asks for that, it takes the place of the function. What this version does not have is
// still called func_Y. The kit lets that through only for AE3_WRAP_IF_THERE, so it is no mistake here.
struct Row {
    Address function = 0;      // on the PS2, in the version that runs. 0: this version has nothing like it (AE3_WRAP_IF_THERE)
    Address own = 0, next = 0; // as in Jumps::Link
    bool replaces = false;
};

struct ObjectFile { // as it lies on the disk
    std::string name; // for people: its path in the folder of the mod, as code/moon.o
    std::string bytes;
};

struct Objects { // all files of one mod, in the memory
    std::vector<Range> code, constants, variables;     // pages of their own: nothing can be written and run at once
    std::vector<Row> rows;
    std::map<std::string, Address, std::less<>> names; // of the functions and variables that other files may use: ae3_on_area is a moment
    std::vector<Address> constructors;                 // in their order
    std::vector<Function> functions;                   // with their sizes, for GameMap::add_functions_of_mods. `source` is empty
    std::set<Address> asks_for;                        // functions of the game that it calls, or whose address it takes by their name, in the version that runs
};

// Why a mod cannot run, as Misfit has it. The sentence names the file by its path in the folder of the mod: "code/moon.o: it is cut off."
struct Unfit : std::runtime_error {
    Unfit(Why why, const std::string &sentence) : std::runtime_error(sentence), why(why) {}
    Why why;
};
Unfit no_room(); // mods_range is full
std::string name_in(const std::filesystem::path &folder, const std::filesystem::path &file); // as ObjectFile::name

// The address in the version that runs, for a name of the decompilation: `kind` is "func_" or "D_", and behind it stands the American address, as in
// func_0051E198. What only another version has carries the tag of that one and the address there: func_JP_001E80D0. Empty: this is no such name. 0: the
// version that runs has nothing like it. Whether a function begins there is another question.
std::optional<Address> address_of(std::string_view name, std::string_view kind, const Places &places);

// What a name of the interface leads to: ae3_log and the others (services.h). `exact`: the file is of the exact form, where a `long` has 64 bits.
// Empty: this version of the port does not have it.
using Look = std::function<std::optional<Address>(std::string_view name, bool exact)>;

// Reads the files of the mod in this folder. More than 16 MB in all of them is an Unfit: the code of all mods together has 8 MB, and the rest is names.
std::vector<ObjectFile> read_objects(const std::filesystem::path &folder, const std::vector<std::filesystem::path> &files);

// Places them one behind the other from `free` on, which then lies behind the last one. They see the names of each other. The memory is that of mods_range,
// and it is made zero here before anything goes into it. If this throws, `free` is as it was, and nothing in front of it has changed.
//
// A name that no file has is looked for in `services` first, then among the functions of the game. memcpy, memmove and memset come from GameMap::symbols: a
// compiler asks for them by itself. The other helpers of the image are only for the exact form, whose code needs them for the arithmetic of the console.
Objects load_objects(std::vector<ObjectFile> files, const GameMap &map, const Look &services, Address &free);
// The same with nothing else in mods_range, and without touching the memory of the game: only to see whether it would work.
Objects look_at_objects(std::vector<ObjectFile> files, const GameMap &map, const Look &services);

} // namespace ae3::mods
