#pragma once
// The window and its messages live on one thread. The game leaves changes here and takes the player's input at each field.
#include "menu.h"
#include "window/presenter.h"
#include "window/window.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace ae3 {

class WindowThread {
public:
    WindowThread(const renderer::Window::Options &options, bool full_screen);
    ~WindowThread();
    renderer::Window &window() { return *window_; }
    bool closed() const { return closed_; }
    void show() { shows_ = true, wake(); }
    void set_form(renderer::Form form) { form_ = form, wake(); }
    // The game's thread for these five. The keys and the mouse belong to the menu while it is `open`.
    void menu(bool open, const platform::Settings &settings);
    void poll(Menu::Input &input, const platform::Settings &settings);
    std::optional<bool> toggled(); // the player has changed the full screen without the menu
    std::pair<std::pair<unsigned, unsigned>, unsigned> sizes(); // of the window as it is, and the height of the largest one
    void resize(const platform::Settings &was, const platform::Settings &now);
    void set_title(std::wstring text);
    void set_notice(std::wstring text);
    std::atomic<bool> screens_changed{false};
    std::atomic<unsigned> marks{0}; // how often the player has pressed F9

private:
    void wake();
    void run(renderer::Window &window, bool full_screen);

    std::thread thread_;
    renderer::Window *window_ = nullptr;
    std::atomic<bool> closed_{false}, ends_{false}, shows_{false};
    std::atomic<renderer::Form> form_{renderer::Form::normal};
    std::mutex lock_;
    Menu::Input input_;
    bool in_menu_ = false, mark_on_f9_ = true;
    bool speed_held_ = false, wait_for_speed_release_ = false; // only the thread calling poll()
    unsigned menu_key_ = 0;
    std::optional<bool> full_, toggled_;
    std::optional<std::pair<unsigned, unsigned>> size_;
    std::pair<unsigned, unsigned> is_;
    unsigned highest_ = 0;
    std::optional<std::wstring> title_, notice_;
    std::wstring last_notice_;
};

} // namespace ae3
