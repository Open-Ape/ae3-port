// ae3-port.ini: what the player can change. A text file for people: it is read once at the start, and written only when there
// is none; after that only the line with the disc image is ever changed. A line that is not understood is named and changes nothing.
#pragma once

#include "keyboard.h"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace platform {

struct Settings {
    // Texts in UTF-8, as they stand in the file. What a path without a drive counts from is up to the program.
    std::string disc, image, patches, cards = "cards", date;
    std::string logs = "logs";
    unsigned keep = 50; // logs of so many starts

    bool quick_station = false, quick_transitions = false; // less waiting for the disc than on the console
    bool steady_intro = false;                             // no hurry of the camera at the start of a stage
    // What the American game takes from an image of another disc: us is its own, jp comes from the Japanese disc and all others from the European one.
    std::string pal_disc, jp_disc;
    bool jp_costumes = false;
    std::string ratchet = "us", tape30 = "us", dialogue = "us", voices = "us", monkey_text = "us", films = "us", title = "us";

    unsigned volume = 80; // 0 to 100
    bool mute = false;

    unsigned width = 960, height = 720; // of the picture in the window
    bool full_screen = false;
    unsigned scale = 0; // times the resolution of the game; 0: as many as the window needs
    bool kei_jacket = false; // lifts its front with his knees
    bool show_speed = false;
    std::string card; // a part of the name of the graphics card that draws; empty: the fastest

    // The choices as one word, for the log; empty if nothing comes from another disc.
    [[nodiscard]] std::string regional_selection() const {
        const bool has_title = title != "us", has_films = has_title || films != "us", has_voices = has_films || voices != "us";
        if (!jp_costumes && ratchet == "us" && tape30 == "us" && dialogue == "us" && monkey_text == "us" && !has_voices) return {};
        return ratchet + (jp_costumes ? "+jp" : "") + "/" + tape30 + "/" + dialogue + "/" + monkey_text + (has_voices ? "/" + voices : "") +
               (has_films ? "/" + films : "") + (has_title ? "/" + title : "");
    }

    KeyMap keys;
    bool controllers_in_background = false;

    std::map<std::string, std::string> tests; // options of the command line that nobody needs for playing, by their name

    std::vector<std::string> complaints; // "line 7: ...", for the player to see

    [[nodiscard]] static Settings read(std::string_view text);
    [[nodiscard]] std::string text() const; // with an explanation of everything
    // Never fails: what goes wrong becomes a complaint, and the settings are the usual ones.
    [[nodiscard]] static Settings load(const std::filesystem::path& file);
    // Writes where the disc image is into the file, for the next start. Everything else in it stays as it is. False if that is not possible.
    [[nodiscard]] static bool remember_disc(const std::filesystem::path& file, const std::string& disc);
};

} // namespace platform
