#pragma once
// Going on after a stop. The game does the same again if it gets the same buttons, the same date and the same memory cards, and every start keeps these
// three in its folder (options.h). So a game that has stopped can be brought back to where it was: the start is gone through once more, as fast as this
// PC can, and some seconds before its end the player takes over.
//
// If somebody has saved in that start, the memory cards are ahead of it. So the way back uses a copy of the cards as they were, in which the same saves come
// about once more. When the player takes over, copy and real cards hold the same, and the game goes on with the real ones without noticing. That is so
// only if nobody has saved in another start since: each start writes down what the cards held after each save (cards.txt), and that is compared first.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace ae3 {

struct EarlierStart {
    std::filesystem::path folder;
    std::string date;         // of the console's clock at the start, as --date wants it
    std::uint64_t fields = 0; // how long it went
    bool quick_station = false;
    bool quick_transitions = false;
    bool steady_intro = false;
    std::string release = "SCUS_975.01"; // of the game: the name of the program on its disc
    std::string regional; // no paths, just the selected alternatives
    bool stopped = false;     // because of a mistake, or because this program or the PC has died, and not because the player had enough
    std::uint64_t last_save = 0; // the field in which something was written to a card for the last time; 0: never
    std::string cards_then;      // what the cards held after that; empty: nothing was written
    std::string on_the_way_to;   // it was going through this earlier start, and the player had not taken over yet

    // Five seconds before its end: enough to keep away from what stopped the game. But never before a save that is on the real cards already.
    std::uint64_t hands_over_at() const; // a field; 0: there is no place for it
    bool fits(const std::filesystem::path &cards) const; // they are as this start has left them
};

std::optional<EarlierStart> read_start(const std::filesystem::path &folder); // empty if a part of it is missing
// The newest one with this release of the game, by the names of the folders; or the one that it was on the way to.
std::optional<EarlierStart> last_start(const std::filesystem::path &folders, std::string_view release);

// The same files with the same contents. A folder that is not there is the same as an empty one.
bool same_files(const std::filesystem::path &one, const std::filesystem::path &other);
std::string contents_of(const std::filesystem::path &folder); // names, sizes and contents of all files as a short number

// Lines of the log that the next start looks for. The first one is new with 0.1.3: before, only the American disc could be there.
constexpr const char *disc_notice = "The disc: ", *regional_notice = "Regional selection: ";
constexpr const char *station_notice = "Space station room sounds load without the DVD wait";
constexpr const char *transition_notice = "Shorter disc waits at the hub, stage selection and seaside";
constexpr const char *intro_notice = "Stage introductions ignore the initial loading delay";
constexpr const char *goes_through = "Goes through ", *player_takes_over = "The player takes over at field", *nobody_goes_on = "Nobody can go on from this start";

} // namespace ae3
