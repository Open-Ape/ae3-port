#pragma once
// What a mod keeps beside the saves of the game: ae3_keep and ae3_kept (tools/modkit/include/ae3_mod.h). It lies in the folder with the memory cards,
// so every copy of that folder has it too:
//
//     <cards>/mods/<id of the mod>/always.bin
//     <cards>/mods/<id of the mod>/<us, eu or jp>/<slot>.bin
//
// The saves of all three versions lie in that folder, and the same slot is another saved game in each.
//
// It follows the saves of the game. What a mod gives is only remembered at first. When the game has written a save, what belongs to it goes to the
// disk, and without a save all of it is forgotten when the program ends. Everything on the thread of the game.
#include "mods/list.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ae3::mods {

class Keep {
public:
    static constexpr std::size_t largest = 64 * 1024; // for each mod and place
    static constexpr int slots = 6, always = -1;      // the places: 0 to 5 for the saved games, and what belongs to none of them (AE3_ALWAYS)

    // `cards` gives the folder with the memory cards of this moment, which is another one once the player takes over a start that is gone through
    // again. Empty: there is no card, and nothing is kept. That is also so before this call. `changed` is called when write() has changed something
    // in that folder. `disc`: the version that runs. A test can leave it out, and then what belongs to a slot lies beside always.bin.
    void use(std::function<std::filesystem::path()> cards, std::function<void()> changed, std::optional<Disc> disc = {});

    // What is on the disk for this place: its size, 0 for nothing, and as much of it as `to` has room for. If the file is there and cannot be read,
    // that is a line in the log, the mod gets nothing, and write() leaves the file alone: the mod does not know what it would write over.
    std::size_t kept(std::string_view mod, int where, std::span<std::uint8_t> to);
    // Remembers this until the next write(), over what the mod has given for this place before. Without any bytes, the file goes. False for a place
    // that is not there, for more than `largest` bytes, or for something that cannot be an id: then nothing changes.
    bool keep(std::string_view mod, int where, std::span<const std::uint8_t> bytes);

    // The game has written a save into this slot, and every mod has had its `saved`. What was given for this slot and for `always` goes to the disk,
    // each as a new file that then takes the place of the old one. What was given for another slot is forgotten, because the game has not saved
    // there. What goes wrong is a line in the log.
    void write(int slot);

private:
    using Place = std::pair<std::string, int>; // the id of a mod, and one of its places

    std::filesystem::path file_for(const Place &place) const; // empty: there is no card

    std::function<std::filesystem::path()> cards_;
    std::function<void()> changed_;
    std::optional<Disc> disc_;
    std::map<Place, std::vector<std::uint8_t>> given_;
    std::set<Place> unreadable_;
};

} // namespace ae3::mods
