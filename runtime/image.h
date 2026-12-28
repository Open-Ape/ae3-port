#pragma once
// The game image: game.elf, its map game.json, and the data of the player's program file (docs/ARCHITECTURE.md, sections 4 and 5).
//
// Order: read_map, load_image, load_program, clear_code, and then the jumps that join them (jumps.h). Problems are std::runtime_error with a
// sentence.
#include "memory.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ae3 {

struct Function {
    Address address = 0;       // on the PS2
    Address at = 0;            // in the image
    std::uint32_t size = 0;    // in the image
    std::string name, source;
    std::string type;          // in LLVM's notation; empty if the function itself is missing
    std::vector<std::string> in; // PS2 registers of the arguments ("a0", "a1:128", "f12", "stack+0"), and of the result.
    std::string out;             // docs/calling-convention.md; has_places says whether the image is built that way
    bool has_places = false;
    std::vector<std::string> missing; // pieces it would need
};

// There are three releases of the game, and an image is made for one of them. The decompilation names everything by its address in the American one, and so
// does this program where it knows a function or a variable of the game. This says where that is in the release that runs. In the American one nothing moves.
class Places {
public:
    std::string release = "SCUS_975.01"; // the name of its program on the disc
    Address here(Address american) const; // 0: this release has nothing like it

    struct Part {
        Address start; // from this American address on
        std::optional<std::int64_t> distance; // everything lies so much further on; none: functions of this release alone
    };
    std::vector<Part> code, data; // by address
    std::map<Address, Address> single; // these come first
};

class GameMap {
public:
    Places places;
    std::string arithmetic;    // "exact" or "fast"
    std::string link;          // "board": calls go to the PS2 addresses; "game": straight to the functions
    std::vector<Function> functions; // by PS2 address
    // Numbers inside of calculations. On the disc they lie beside the data, and the original reads them there. The compiled game has them in its
    // code, so whoever changes them in the memory changes nothing. By address, in this release. An image from before tools/gamebuild wrote them down
    // has none.
    std::vector<Range> constants;

    const Function *find(Address address) const;     // the function that starts at this PS2 address
    const Function *containing(Address image) const; // the function whose code holds this address of the image, or of a mod
    std::string describe(Address image) const;       // for people: name, PS2 address, source, distance from the start
    std::string describe_start(Address address) const; // for people: the function with this PS2 address, in short

    struct Symbol {
        Address start, size;
        std::string name;
    };
    std::vector<Symbol> symbols; // everything with a name in game.elf, by address; filled by load_image

    void sort(); // after the functions have changed

    // Those of mods, for containing() and describe(), so that a report can name them. They have no address on the PS2, and source says whose they
    // are, as "mod moon-jump". A report reads their code, so all of `size` has to be in the memory.
    void add_functions_of_mods(std::vector<Function> more);

private:
    std::vector<std::uint32_t> by_image_; // indexes of functions, by image address
    std::vector<Function> of_mods_;       // by image address
};

GameMap read_map(const std::filesystem::path &game_json);

// The image for one release of the game. `folder` has a folder for each release, with the name of its program, or it has a single image itself. Empty if
// there is none for this release; std::runtime_error if there is one and it cannot be used.
struct GameImage {
    std::filesystem::path folder;
    GameMap map;
};
std::optional<GameImage> find_image(const std::filesystem::path &folder, std::string_view release);

// Places the segments of game.elf, each with the access it asks for, and reads its symbols into the map. Refuses a file that
// is not such an image, or that does not belong to the map.
void load_image(const std::filesystem::path &game_elf, GameMap &map);

// Copies the player's program file to its PS2 addresses, uninitialised data included. The second form gets the content of the file.
void load_program(const std::filesystem::path &program);
void load_program(std::string name, std::string bytes);

// What of the memory the program file itself has filled: its code and its data. Behind that lies nothing of the disc: first the variables that begin
// with 0, whose place the game clears when it starts, and then what it shares out while it runs. Empty before load_program().
Range contents_of_program();

// The pages with the original's code: from the start of memory to the page with the last function. The jumps will stand there.
Range jump_pages(const GameMap &map);

// The original code is not needed. This fills its place with instructions that stop, so that a call to an address where no
// function starts is noticed.
void clear_code(const GameMap &map);

std::string read_file(const std::filesystem::path &file);

} // namespace ae3
