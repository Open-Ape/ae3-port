#pragma once
// The game's window: draws with the graphics card and keeps the game at the speed of the console. Hidden, it only writes pictures as
// PNG files and lets the game run as fast as it can.
//
// The window lives on a thread of its own, so it answers while the game calculates, and the game runs on while somebody drags the window.
// The game's lists run on a second thread (graphics.h), and what they draw goes to the graphics card on a third (drawing_thread.h). The game's thread
// waits for the screen.
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace renderer {
enum class Form;
}
namespace ae3 {

class Screen {
public:
    struct Options {
        bool hidden = false;
        bool kei_jacket = false;
        bool pal = false;                // the game draws for a European television: 512 lines, 50 fields a second
        std::uint32_t screen_size = 0;   // where the game keeps what is set behind "Screen size" in its options. 0: nobody knows
        std::filesystem::path pictures;  // where PNG files go, if anywhere
        std::uint64_t every = 300, from = 0; // fields between them, and the first one
        unsigned scale = 3;              // times the game's resolution; 0: as many as the window needs and the card can draw in time
        std::uint32_t width = 960, height = 720; // of the window's inside
        std::string card;                // a part of the name of the one that draws; empty: the fastest
        std::uint64_t lose_card_at = 0;  // for a test: from this field on another device has to draw, as after a new start of the driver
        bool full_screen = false, show_speed = false;
        std::filesystem::path marks;     // where a picture goes when the player presses F9, if anywhere
        // An earlier start is gone through once more until the player takes over (again.h): how far it is, from 0 to 1, and whether the player presses
        // a button. Until then the game runs as fast as it can; then it stands still until a button is pressed.
        std::function<double()> way_to_player;
        std::function<bool()> pressed;
    };
    explicit Screen(const Options &options);
    ~Screen();
    bool closed() const; // by the player: then the game ends at its next field
    void on_drawing_thread(std::function<void()> work); // waits for it
    bool waits_for_player() const; // the game stands still until a button is pressed
    void say(const std::string &text); // over the picture, while no new one comes; empty: nothing any more. From any thread
    bool looks_for_card() const; // it was lost, for example because its driver is replaced: the game waits, and that can take some seconds

private:
    void field();
    void wait_for_player();
    void set_title(const wchar_t *more);
    void show_later(std::function<void()> work);
    void wait_for_all_but(std::size_t pictures);
    void draw(bool shows, bool late, const std::array<std::uint64_t, 15> &registers, bool second_field, renderer::Form form, const std::filesystem::path &file);
    void make_device(bool again);
    void fit_scale();

    struct Parts;
    std::unique_ptr<Parts> parts_;
};

} // namespace ae3
