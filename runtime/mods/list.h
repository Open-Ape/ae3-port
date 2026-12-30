#pragma once
// Which mods run in this start, in which order and with which settings, and why the others do not. It needs no game, no disc and no window. What the
// files of a mod and of the player may say, and every rule, stands in docs/mods/FORMATS.md.
//
// A broken mod never stops the game from starting. So nothing here throws because of what a mod or the player's list holds: the mod is left out, with a
// sentence for the player. All of it is called on the thread that starts the game, before the game runs. After that a List is only read, by any thread.
#include "mods/sums.h"

#include <filesystem>
#include <map>
#include <memory>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ae3::mods {

// Of the interface for program code: AE3_INTERFACE in tools/modkit/include/ae3_mod.h, and a test compares the two. 0: on trial, it may still change.
inline constexpr int interface_number = 0;

enum class Disc { us = 1, eu = 2, jp = 3 };            // the numbers that ae3_disc() gives
std::optional<Disc> disc_of(std::string_view release); // SCUS_975.01, SCES_536.42 or SCPS_150.96. Empty: another one, or none
const char *word_for(Disc disc);                       // us, eu, jp, as in mod.json

enum class Changes { look, play, mode, progress }; // picture and sound, how the game plays, a separate way to play, or what the player can reach
struct Effect {
    const char *name;
    bool recorded, saves_apart, guards_best_times; // copy the normal saves before a recorded start that uses them
};
Effect effect_of(Changes changes);
inline const char *word_for(Changes changes) { return effect_of(changes).name; }

struct Setting {
    std::string key;
    enum class Kind { tick, number, choice } kind = Kind::tick;
    double from = 0, to = 0, step = 0;             // of a number
    std::vector<std::string> choices;              // their keys, in the order of the file
    std::variant<bool, double, std::string> value; // of this start: a tick, a number or the key of a choice. Always one that mod.json allows
    std::string name{}, group{}, about{};          // for the menu in the game
    std::vector<std::string> choice_names{};       // in the same order as the keys
    bool from_disc = false;                      // works only with the files named by the mod in from_disc

    std::string json() const; // for list.json and recorded buttons
    double number() const;    // the same as a number: 0 or 1 for a tick, the place of a choice from 0 on
    std::string text() const; // as it stands in the log: yes or no, 0.3, or the key of a choice
};

struct Need {
    std::string id, from; // the smallest version. Empty: any
};

// What a mod takes from the player's Japanese disc: the entry `from_disc` of mod.json
enum class DiscState {
    own,          // that disc is the one in the game, so everything is there already
    here,
    none,         // no image of it is chosen
    gone,         // the image cannot be found or read
    wrong,        // it is another disc, or not whole
    not_this_time // the port goes on from a start that did not have it
};
const char *word_for(DiscState state); // those of --check-mods. The last one is never in there
struct SecondDisc {
    DiscState state = DiscState::none;
    std::string why = {}; // of `wrong`, whole sentences: "This is the American version of Ape Escape 3." Of `gone`, if it is there: "its drive does not answer"
    std::vector<std::size_t> damaged = {}; // of `here`: places in FromDisc::files. A part of each is damaged in the image, so nothing of it comes
    std::vector<std::string> remarks = {}; // for the maker and for the log: "the Japanese disc has no stage/asia_x"
};
struct FromDisc {
    std::vector<std::string> files, without; // files, and folders with all that is in them, behind debug/jp/ in the archive
    std::string what;                        // comes from there, for the player: "Eight more places"
    bool needed = false;                     // the mod does not run without it
    SecondDisc disc = {};                    // in this start
};

struct CheckedValues;
struct Mod {
    std::string id, name, version;
    std::string about{};             // in one line for the menu in the game
    std::filesystem::path folder;
    bool is_ours = false;            // it came with the port, and nobody has to allow its code
    Changes changes = Changes::play; // as it is treated, which can be more than mod.json says
    bool saves_apart = false;        // because it is `progress`, or because the player wants it
    std::vector<Need> needs;
    std::vector<std::string> not_with;
    std::vector<Setting> settings;   // in the order of the file
    std::vector<std::filesystem::path> objects; // program code for the version of the game that runs
    std::optional<FromDisc> from_disc;
    bool has_files = false, has_textures = false, has_values = false, has_scripts = false, has_source = false;
    std::string sum, code_sum;       // 64 digits (sums.h). code_sum is empty if there is neither code nor a script

    std::shared_ptr<const CodeFiles> code_files{}; // individual files behind code_sum, for the loader
    std::vector<Disc> discs{};   // from the selected mod.json, also the default for its numbers
    std::string values_sum{};    // of values.json in sum
    mutable std::shared_ptr<const CheckedValues> checked_values{}; // filled by the check at start, before the list is shared
    const Setting *setting(std::string_view key) const; // null: it has none with this key
};

// Why a mod that the player has switched on does not run. The words are those of --check-mods.
enum class Why {
    disc, needs, not_with, newer, older, broken, value, closed,
    asks,     // nobody has allowed its code yet
    this_time, // --without, or the answer to the question after a bad end
    other_disc // it needs files from the player's Japanese disc, and cannot have them
};
const char *word_for(Why why);

struct Misfit {
    Why why = Why::broken;
    std::string sentence; // for the player: "It is for the Japanese disc, and yours is American."
};

struct LeftOut {
    std::string id, name; // of a folder that cannot be read: the name of the folder, twice
    Misfit because;
};

// Two mods want the same thing, and the higher one gets it. files.h, values.h and code.h find these.
struct Win {
    std::string mod, over; // ids
    std::string in;        // what it is about, as a player reads it: "how fast you fall", "the file etc/charselect/ui.pck"
};

struct List {
    std::optional<Disc> disc;         // that runs. Empty: none is known
    std::vector<Mod> on;              // the highest one first: it wins
    std::vector<LeftOut> left_out;    // of those that are switched on
    std::string problem;              // for the player: list.json is there and cannot be read, so no mod is on. Empty: all is well
    std::vector<std::string> remarks; // for the log, which is not open yet while mods are chosen: an unknown entry, a setting outside of its limits
    std::optional<bool> recorded_apart = {}; // a replay keeps its folder even if the only mod was visual and is gone
};

// What the settings and the command line want. All folders are whole paths.
struct Wish {
    bool on = true;                   // no: only `single` counts
    std::filesystem::path players;    // the player's folder, with list.json. Each of these folders may be missing
    std::filesystem::path ours;       // the folder with the mods that came with the port
    std::filesystem::path single;     // --mod: this one is on, above all others, and nobody has to allow it. Another one with its id counts as not there
    std::vector<std::string> without; // ids that are left out in this start
    std::string release;              // SCUS_975.01 and so on. Empty: no disc is known, so nobody is left out because of it
    std::string port_version;         // 0.1.4
    // Looks for what a mod wants from the Japanese disc. Asked only if that is not the one in the game, and for a start only about mods that nothing else keeps
    // from running. Null: nobody has chosen an image of it
    std::function<SecondDisc(const FromDisc &)> second_disc = nullptr;
    std::map<std::string, std::string> allowed_code = {}; // from [allowed code] in the settings
    bool allows(const Mod &mod) const;
    Wish choices() const; // the player's list, even during a start without some or all mods
};
// Two mods that do not go together can still both be on in it: see leave_out_the_lower().
List read_list(const Wish &wish);

// The mods of an earlier start, for going on from there (program/again.h): those that were more than `look`, with their settings of that time, and the
// `look` ones of today. `recorded` is what for_the_recording() gave then. If a mod is gone, has other contents or is left out now, `why_not` gets a sentence
// for the player, "You cannot go on from that place without Moon jump.", and the list that comes back is not to be used. Otherwise why_not is empty.
List read_list_again(const Wish &wish, std::string_view recorded, std::string &why_not);

// A mod that is there, with all that can be said about it alone. The functions above and --check-mods are made of these.
struct Candidate {
    Mod mod;                          // as far as it could be read. `folder` is empty if there is none
    bool on = false;                  // the player has switched it on
    std::string allowed_code;         // the sum of the code that he has allowed
    std::optional<Misfit> misfit;     // why it cannot run, whatever the others do. `asks` is not here: see is_allowed()
    std::vector<std::string> remarks; // about its mod.json and its settings, for the log

    bool is_allowed() const { return !mod.sum.empty() && (mod.is_ours || is_single || mod.code_sum.empty() || mod.code_sum == allowed_code); }
    bool is_single = false;           // --mod
};
struct Candidates {
    std::optional<Disc> disc;
    std::vector<Candidate> all;       // --mod first, then the player's list, the port's list and the others by id
    std::string problem;              // as in List
    std::vector<std::string> remarks; // about list.json, for the log
};
// `closely`: whose files are looked at. That takes time, so a start asks only for the mods that it needs. The others have no sums, and nobody knows whether
// they fit.
Candidates find_candidates(const Wish &wish, const std::function<bool(const Candidate &)> &closely);
// For the menu: the port's mods first, then the player's. The list of the running game never changes.
Candidates inspect_all(const Wish &wish);
void update_menu(Candidates &page, const Wish &wish, const List *running);
Candidates for_the_menu(const Wish &wish, const List *running = nullptr);
inline constexpr auto ask_in_launcher = "Open-Ape needs to ask you first. Allow this mod there.";
// Write just one setting, or with nullptr switch the mod on or off. Empty: written. Otherwise a sentence for the player.
std::string save_choice(const Wish &wish, const Candidate &one, const Setting *setting);

// The list that comes of them. 'also' counts as on and allowed. A start asks for discs here, then calls finish_choice when the game is loaded.
// The menu and --check-mods supply the disc answers and checks at once. Advice and recordings need the selection before disc checks.
using CheckMod = std::function<std::optional<Misfit>(const Mod &)>;
void finish_choice(List &list, const CheckMod &check);
struct Checks {
    CheckMod game = {};
    const Candidate *also = nullptr;
    const Wish *at_start = nullptr;
    bool advice = false; // before a recovery question only the names are known. Nothing is going to run
};
List decide(const Candidates &choices, const Checks &checks = {});
Misfit not_allowed(const Candidate &one); // `asks`, with the sentence for one whose code is not

// How it is with the files that a mod takes from the Japanese disc, in this start
SecondDisc look_for_disc(const FromDisc &from, const Wish &wish);
// Whole sentences for the player about these files. Both are empty if they are all there.
std::string why_not_there(const SecondDisc &disc); // "No image of the Japanese disc is chosen."
std::string what_is_missing(const FromDisc &from); // "No image of the Japanese disc is chosen, so this is missing: Eight more places."

// Takes a mod out of those that run, and with it all that need it, each with a sentence about the one that it needs. If it does not run, nothing happens.
void leave_out(List &list, std::string_view id, const Misfit &because);
// Of two mods that do not go together (`not_with` in one of them) the lower one is left out. Only when everything else is decided: a mod that does not run
// for another reason must not take the place of one that could.
void leave_out_the_lower(List &list);

bool changes_the_game(const List &list); // one of them is more than `look`
bool saves_apart(const List &list);      // one of them keeps its saves apart from the normal ones

// The lines that a log has if a mod is on or left out, and the remarks; without any there is none. `cards`: the folder that holds the saves of this start.
std::vector<std::string> lines_for_the_log(const List &list, const std::filesystem::path &cards);
// Ids, versions, sums and settings of the mods that are more than `look`, in one line as in FORMATS.md, section 14, the settings of each in the order of
// their keys. Empty if there are none. The optional jp array names the paths that were damaged, counted from 1.
std::string for_the_recording(const List &list);
enum class SameMods { yes, but_for_the_disc, no };
SameMods compare_recorded(std::string_view one, std::string_view other); // two of these lines
// Why a start with this list cannot play what was recorded with that line, if they differ only in the disc: whole sentences for the player
std::string why_the_disc_differs(const List &list, std::string_view recorded);

} // namespace ae3::mods
