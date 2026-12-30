// ae3-port.ini: read at the start. Changes in the menu leave the player's other lines and comments in place.
#pragma once

#include "layout.h"

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace platform {

inline constexpr std::string_view frame_rates[]{"original", "60", "90", "120", "144", "165", "180", "240", "screen"};

struct Settings {
    // Texts in UTF-8, as they stand in the file. What a path without a drive counts from is up to the program.
    std::string disc, image, patches, cards = "cards", date;
    std::string logs = "logs";
    unsigned keep = 50; // logs of so many starts

    bool mods = true;                 // no: the game starts without any, whatever the list of mods says
    std::string mods_folder = "mods"; // that list and the mods themselves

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
    std::string fps = "60"; // original, a frame rate or screen. Fixed for the whole run.
    unsigned scale = 0; // times the resolution of the game; 0: as many as the window needs
    bool kei_jacket = false; // his knees and his undershirt stay inside it
    bool see_farther = false; // delay shrinking distant monkeys and show some scenery sooner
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

    Layout controller;
    std::map<std::string, std::map<Action, std::uint32_t>> model_buttons; // only the lines that override [controller]
    [[nodiscard]] Layout layout_for(const std::string& model) const;
    std::string player1 = "automatic", player2 = "automatic", stick = "original", dpad_stick = "none";
    unsigned trigger = trigger_pressed, rumble = 100;
    bool swap_sticks = false;

    bool slanted = false; // finer slanted surfaces, for the ground far away
    unsigned brightness = 100, contrast = 100, colour = 100;
    std::string television = "none";
    std::string menu_key = "F1", menu_button = "automatic", speed_key = "Tab", fast = "2";
    bool menu_hint = true; // the next start tells how the menu is opened
    bool mods_hint = true; // the first visit to the title tells where to find the mods
    unsigned text_size = 100;
    bool speed_sound = true;

    std::map<std::string, std::string> allowed_code; // read only, by mod id
    std::map<std::string, std::string> tests; // options of the command line that nobody needs for playing, by their name

    std::vector<std::string> complaints; // "line 7: ...", for the player to see

    [[nodiscard]] static Settings read(std::string_view text);
    [[nodiscard]] std::string text() const; // with an explanation of everything
    // Never fails: what goes wrong becomes a complaint, and the settings are the usual ones.
    [[nodiscard]] static Settings load(const std::filesystem::path& file);
    // Writes where the disc image is into the file, for the next start. Everything else in it stays as it is. False if that is not possible, after trying
    // for a second.
    [[nodiscard]] static bool remember_disc(const std::filesystem::path& file, const std::string& disc);
    // Writes what is different from `before` into the file. Everything else in it stays as it is, also what another program has changed in the meantime.
    // False if that is not possible, after trying for a second: not for the game's thread.
    [[nodiscard]] bool save_changes(const std::filesystem::path& file, const Settings& before) const;
};

} // namespace platform
