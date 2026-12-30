#pragma once
// The game's window: draws with the graphics card and keeps the game at the speed of the console. Hidden, it only writes pictures as
// PNG files and lets the game run as fast as it can.
//
// The window lives on a thread of its own, so it answers while the game calculates, and the game runs on while somebody drags the window.
// The game's lists run on a second thread (graphics.h), and what they draw goes to the graphics card on a third (drawing_thread.h). The game's thread
// waits for the screen.
#include "menu.h"
#include "window/look.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace renderer {
enum class Form;
class Replacements;
}
namespace ae3 {
class Jumps;

class Screen {
public:
    struct Options {
        bool hidden = false;
        bool kei_jacket = false;
        bool see_farther = false;
        std::function<bool(std::uint64_t, bool)> recorded_distance;
        std::function<void(std::uint64_t, bool)> drew_farther;
        bool pal = false;                // the game draws for a European television: 512 lines, 50 fields a second
        std::uint32_t screen_size = 0;   // where the game keeps what is set behind "Screen size" in its options. 0: nobody knows
        std::filesystem::path pictures;  // where PNG files go, if anywhere
        std::uint64_t every = 300, from = 0; // fields between them, and the first one
        unsigned scale = 3;              // times the game's resolution; 0: as many as the window needs and the card can draw in time
        renderer::Look look{};
        bool slanted = false;            // finer slanted surfaces: the card draws everything twice for them
        std::uint32_t width = 960, height = 720; // of the window's inside
        std::string card;                // a part of the name of the one that draws; empty: the fastest
        std::uint64_t lose_card_at = 0;  // for a test: from this field on another device has to draw, as after a new start of the driver
        bool full_screen = false, show_speed = false;
        std::filesystem::path marks;     // where a picture goes when the player presses F9, if anywhere
        // The port's menu. All of it is called and touched on the game's thread, also while the game stands still.
        std::function<Menu::Input()> menu_input{};   // the controllers, or a script. Without it there is no menu, and it needs `player`
        std::function<void(bool)> menu_pause{};      // the game stands still from here on, or goes on
        std::function<void(unsigned)> sound_speed{}; // per cent, 0 for no limit
        platform::Settings *player = nullptr;        // what the menu changes, for the controllers and the speaker as well
        std::filesystem::path menu_file{};           // where the changes are kept for the next start, if anywhere
        std::string version{};
        const mods::List *mods = nullptr; // of this start, for the menu
        const mods::Wish *mod_folders = nullptr; // where to look and write for the next start
        std::function<bool()> at_title{}; // the title screen of this start has come up
        // An earlier start is gone through once more until the player takes over (again.h): how far it is, from 0 to 1, and whether the player presses
        // a button. Until then the game runs as fast as it can; then it stands still until a button is pressed.
        std::function<double()> way_to_player;
        std::function<bool()> pressed;
        std::shared_ptr<renderer::Replacements> replacements; // pictures of mods in place of the game's. Null: there are none
        Jumps *jumps = nullptr; // for observing the drawing of a game on a fast display
        std::optional<bool> (*second_half_of_film)(bool next) = nullptr; // frame_rate.h; nothing: the number of the field says it
    };
    explicit Screen(const Options &options);
    ~Screen();
    void stop_observing(); // after the last game call, before dumping memory
    void set_look(const renderer::Look &look); // game thread, for the next picture
    void set_scenery(bool slanted, bool farther);                 // game thread, for the next lists
    bool closed() const; // by the player: then the game ends at its next field
    bool start_again() const; // the player has asked for a new start in Mods
    std::shared_ptr<void> keep_window() const; // until the next start has a window of its own
    void on_drawing_thread(std::function<void()> work); // waits for it
    bool waits_for_player() const; // the game stands still until a button is pressed
    bool same_menu_picture(); // watchdog only: still submitting or waiting for the same menu picture as at the last look
    void say(const std::string &text); // over the picture, while no new one comes; empty: nothing any more. From any thread
    bool looks_for_card() const; // it was lost, for example because its driver is replaced: the game waits, and that can take some seconds

private:
    void field();
    bool second_half(bool next = false) const; // of the lines of a film, for the picture that is shown now, or for the one that follows
    void wait_for_player();
    void set_title(const wchar_t *more);
    void show_later(std::function<void()> work, unsigned mark = 0);
    void wait_for_all_but(std::size_t pictures);
    void collect_times(std::uint64_t through, bool final = false);
    void draw(bool shows, bool late, const std::array<std::uint64_t, 15> &registers, bool second_field, renderer::Form form,
              const std::filesystem::path &file, const renderer::Overlay &overlay = {}, bool again = false);
    void look_at_menu();
    void menu_hints();
    void wait_for_menu();
    void apply_menu();
    void set_speed(unsigned percent);

    struct Parts;
    struct Card;
    struct ExtraPictures;
    std::unique_ptr<Parts> parts_;
};

} // namespace ae3
