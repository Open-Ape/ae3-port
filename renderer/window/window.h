// The window of the game: a plain Windows window that keeps its picture while it is moved and resized, knows screens of
// different density, and fills the screen without a border on Alt+Enter. It knows nothing about drawing.
#pragma once

#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <string>
#include <utility>

struct HWND__;

namespace renderer {

class Window {
public:
    struct Options {
        std::wstring title;
        std::uint32_t width = 960, height = 720; // of the inside, on a screen of ordinary density; at most what fits on the screen
        bool hidden = false;                     // show() does nothing: for tests, nobody sees the window or loses the focus
    };
    struct Events { // called from pump(), on its thread
        // A virtual key of Windows. `repeated`: it is held down.
        std::function<void(unsigned key, bool repeated)> key;
        std::function<void(int x, int y, int wheel, bool choose, bool back)> mouse; // only while the pointer is shown. wheel: 120 for a notch
        std::function<void(bool on)> full_screen; // the player has changed it with Alt+Enter
        // Windows has taken over the loop, or the window needs a picture at once. `needed`: draw and present now, because the
        // size has changed or the picture was lost. Otherwise it is only a chance to go on while the user holds the frame or a
        // menu, about every 15 ms.
        std::function<void(bool needed)> draw;
        std::function<void()> screens_changed; // another resolution, rate or number of screens
    };
    Events events;

    // Makes the calling thread aware of the density of each screen. All calls come from this thread; only handle(), width(), height()
    // and minimized() may be asked by any other as well.
    explicit Window(const Options&);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void show(); // call it when the first picture is there, so that no empty window appears

    // Handles all messages that are waiting. False when the user has closed the window; it still exists then, so that the
    // swap chain can go first. Exceptions of the events come out here.
    [[nodiscard]] bool pump();
    void wait(unsigned milliseconds); // until a message comes, at most so long
    void close() { closed_ = true; }

    void set_full_screen(bool on); // not while it is minimized
    [[nodiscard]] bool full_screen() const { return full_screen_; }
    void show_pointer(bool show); // also in full screen, where the player does not see it otherwise
    // The size of the ordinary window in the units of Options, also while it is something else: full screen, maximized or minimized. Around the same middle;
    // where the screen is too small for it, it keeps the form that was asked for.
    void resize(unsigned width, unsigned height);
    [[nodiscard]] std::pair<unsigned, unsigned> size() const;
    [[nodiscard]] unsigned highest(double form) const; // that fits on the screen, if it is `form` times as wide as high
    void set_title(const std::wstring& title);
    // A few lines in a box over the middle of the picture, for a time in which no new one comes. It takes no key and no click away from the window. Empty: it goes.
    void set_notice(const std::wstring& text);
    [[nodiscard]] HWND__* notice() const { return notice_; }
    // Makes the inside `to` times as wide as high, at the same height or as large as the screen allows, if it is `from` times as wide as high now. A window
    // that the user has given a form of its own stays. Full screen, maximized or minimized: for when it is an ordinary window again.
    void change_form(double from, double to);

    [[nodiscard]] HWND__* handle() const { return window_; }
    [[nodiscard]] std::uint32_t width() const { return width_; } // of the inside, in pixels of the screen
    [[nodiscard]] std::uint32_t height() const { return height_; }
    [[nodiscard]] bool minimized() const { return minimized_; }

private:
    struct Procedure; // what Windows calls
    long long message(unsigned what, unsigned long long w, long long l);
    struct Place {
        int left = 0, top = 0, right = 0, bottom = 0;
        bool maximized = false;
    };
    struct Frame { // how much the frame adds, and how much room the screen has for both
        int width, height, most_width, most_height;
        [[nodiscard]] std::pair<int, int> fit(double inside_width, double inside_height) const;
    };
    [[nodiscard]] Place ordinary() const;
    [[nodiscard]] Frame frame() const;
    void set_inside(double width, double height, bool shows_it);
    void fill_screen();
    void place_notice();

    HWND__* window_ = nullptr;
    HWND__* notice_ = nullptr;
    void* notice_font_ = nullptr;
    void* density_before_ = nullptr;
    std::exception_ptr error_;
    std::atomic<std::uint32_t> width_ = 0, height_ = 0;
    std::atomic<bool> minimized_ = false;
    bool hidden_, closed_ = false, full_screen_ = false, changing_ = false, pointer_ = false;
    Place before_; // where it goes when it leaves the full screen
};

} // namespace renderer
