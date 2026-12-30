#pragma once
// What a start of the program is to do: from the settings file ae3-port.ini, and from the command line, which comes first.
#include "mods/list.h"
#include "platform/settings.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace ae3 {

struct Options {
    platform::Settings settings;
    std::filesystem::path settings_file; // from which they come; empty if they were not read
    std::filesystem::path disc, image, patches, cards; // image: the folder with a folder for each release of the game, or with one image
    bool disc_from_settings = false;
    bool regional_off = false; // this start uses the content of the main disc
    std::string program = "SCUS_975.01"; // on this disc: it says which release of the game this is (which_disc.h)
    std::filesystem::path session; // the folder of this start: log, pressed buttons, the memory cards as they were. Empty with --log
    std::filesystem::path log;
    std::string date;
    std::filesystem::path again; // the folder of an earlier start that is gone through once more, until the player takes over (again.h)

    // Mods (docs/mods/FORMATS.md, "Settings and options")
    mods::Wish mods;                    // its release comes when the disc is known
    std::string check_mods;             // --check-mods: "json" or "text". Then this start only says what is wrong with them
    std::filesystem::path textures_out; // --textures-out: for makers, a folder that gets every texture

    // For looking for mistakes
    std::filesystem::path input, record, memory, pictures, sound, profile, coverage;
    std::filesystem::path menu_test; // hidden tests, separate from the game's buttons
    std::string watch, draw = "window";
    std::string oddities; // --oddities: "stop" or "go on" where the game does something that is not known here. Empty: as plays() says
    std::uint64_t lose_card = 0; // --lose-card: at this field the graphics card is taken for lost
    std::uint64_t every = 300, fields = 0, profile_from = 0, pictures_from = 0; // the last two: nothing before this field
    double seconds = 0;

    // Somebody sits in front of it: a window, controllers, sound, and messages where something is wrong. Otherwise nothing of this program ever
    // appears on the screen or can be heard.
    bool plays() const { return draw == "window" && !fields && seconds == 0 && check_mods.empty(); }
    bool strict() const { return oddities.empty() ? !plays() : oddities == "stop"; } // common/oddities.h
};

// Paths in the settings file count from the folder of the file; those of the command line from the current one.
Options read_options(); // std::runtime_error with a sentence
bool only_answers();    // the program has answered a question and there is nothing to start
void print(const std::string &text); // for a person at a prompt, for a script that reads it, or in a window for somebody who has neither
bool somebody_plays();  // the same question before the options can be read, from the command line alone: nobody only if it asks for a test

// Makes the folder of this start, with a name made from the date of Windows, and removes the oldest ones, but never the replay source or a live save.
void make_session(Options &options, const std::filesystem::path &kept, const std::filesystem::path &normal_cards = {});

std::filesystem::path path_from(const std::string &utf8);
std::string text_of(const std::filesystem::path &path); // UTF-8

} // namespace ae3
