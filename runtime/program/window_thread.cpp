#include "window_thread.h"

#include "platform/keyboard.h"

#include <windows.h>

#include <algorithm>
#include <future>
#include <utility>

namespace ae3 {
namespace {

constexpr double width_of(renderer::Form form) { return form == renderer::Form::wide ? 16.0 / 9 : 4.0 / 3; }

} // namespace

WindowThread::WindowThread(const renderer::Window::Options &options, bool full_screen)
{
    std::promise<renderer::Window *> made;
    auto waiting = made.get_future();
    thread_ = std::thread([this, options, full_screen, &made] {
        std::optional<renderer::Window> window;
        try {
            window.emplace(options);
        } catch (...) {
            return made.set_exception(std::current_exception());
        }
        window->events.screens_changed = [this] { screens_changed = true; };
        window->events.key = [this](unsigned key, bool repeated) {
            const std::lock_guard hold(lock_);
            if (key == VK_F9 && !repeated && !in_menu_ && mark_on_f9_)
                marks++;
            if ((in_menu_ || key == menu_key_ || key == VK_ESCAPE) && (!repeated || input_.key.empty())) // a press that nobody has seen yet stays one
                input_.key = platform::name_of_key(static_cast<std::uint8_t>(key)), input_.repeated = repeated;
        };
        window->events.mouse = [this](int x, int y, int wheel, bool choose, bool back) {
            const std::lock_guard hold(lock_);
            if (wheel) input_.wheel += wheel;
            else if (!input_.click && !input_.back) { // a press stays until the menu has seen it, with its place
                input_.x = x, input_.y = y;
                input_.click = choose, input_.back = back, input_.moved = true;
            }
        };
        window->events.full_screen = [this](bool on) {
            const std::lock_guard hold(lock_);
            toggled_ = on;
        };
        is_ = window->size(), highest_ = window->highest(width_of(renderer::Form::normal));
        made.set_value(&*window); // and `made` is gone
        run(*window, full_screen);
    });
    try {
        window_ = waiting.get();
    } catch (...) {
        thread_.join();
        throw;
    }
}

WindowThread::~WindowThread()
{
    const HWND window = window_->handle(); // once ends_ is set, its thread can be done with it at any moment
    ends_ = true;
    PostMessageW(window, WM_NULL, 0, 0);
    thread_.join();
}

void WindowThread::menu(bool open, const platform::Settings &settings)
{
    {
        const std::lock_guard hold(lock_);
        in_menu_ = open;
        menu_key_ = platform::key_of(settings.menu_key).value_or(0);
        mark_on_f9_ = menu_key_ != VK_F9 && platform::key_of(settings.speed_key) != VK_F9;
        for (std::size_t i = 0; mark_on_f9_ && i < platform::action_count; ++i)
            if (std::ranges::count(settings.keys[static_cast<platform::Action>(i)], VK_F9)) mark_on_f9_ = false;
        input_ = {};
    }
    wake(); // for the pointer
}

void WindowThread::poll(Menu::Input &input, const platform::Settings &settings)
{
    const bool focused = GetForegroundWindow() == window_->handle();
    input.focused = focused;
    if (!focused && !settings.controllers_in_background)
        for (auto &device : input.devices) device.now = {}, device.silent = true; // held input is not a fresh press on return
    input.key_down = [focused](std::uint8_t key) { return focused && platform::key_is_down(key); };
    const auto fast = platform::key_of(settings.speed_key);
    const bool held = fast && input.key_down(*fast);
    const bool alt = held && input.key_down(VK_MENU);
    // Tab may still be down when Alt is released or the game gets focus back.
    if (!focused || (alt && !speed_held_)) wait_for_speed_release_ = true;
    else if (!held) wait_for_speed_release_ = false;
    speed_held_ = held;
    input.fast = held && !alt && !wait_for_speed_release_;
    const std::lock_guard hold(lock_);
    if (focused) {
        input.key = input_.key, input.repeated = input_.repeated;
        input.click = input_.click, input.back = input_.back, input.moved = input_.moved;
        input.x = input_.x, input.y = input_.y, input.wheel = input_.wheel;
    }
    input_ = {};
}

std::optional<bool> WindowThread::toggled()
{
    const std::lock_guard hold(lock_);
    return std::exchange(toggled_, {});
}

std::pair<std::pair<unsigned, unsigned>, unsigned> WindowThread::sizes()
{
    const std::lock_guard hold(lock_);
    return {is_, highest_};
}

void WindowThread::resize(const platform::Settings &was, const platform::Settings &now)
{
    {
        const std::lock_guard hold(lock_);
        if (was.full_screen != now.full_screen) full_ = now.full_screen;
        if (was.width != now.width || was.height != now.height) size_ = {now.width, now.height};
    }
    wake();
}

void WindowThread::set_title(std::wstring text)
{
    {
        const std::lock_guard hold(lock_);
        title_ = std::move(text);
    }
    wake();
}

void WindowThread::set_notice(std::wstring text)
{
    {
        const std::lock_guard hold(lock_);
        if (text == last_notice_)
            return;
        last_notice_ = text;
        notice_ = std::move(text);
    }
    wake();
}

void WindowThread::wake() { PostMessageW(window_->handle(), WM_NULL, 0, 0); }

void WindowThread::run(renderer::Window &window, bool full_screen)
{
    bool shown = false;
    renderer::Form form = renderer::Form::normal;
    while (!ends_) {
        if (!closed_ && !window.pump()) {
            closed_ = true;
            ShowWindow(window.handle(), SW_HIDE); // it stays until the swap chain is gone, but the player has seen the last of it
        }
        if (shows_ && !std::exchange(shown, true)) {
            if (full_screen)
                window.set_full_screen(true);
            window.show();
            SetForegroundWindow(window.handle());
        }
        if (const renderer::Form wanted = form_; wanted != form)
            window.change_form(width_of(std::exchange(form, wanted)), width_of(wanted));
        std::optional<std::wstring> text, notice;
        std::optional<bool> full;
        std::optional<std::pair<unsigned, unsigned>> size;
        bool pointer;
        {
            const std::lock_guard hold(lock_);
            text.swap(title_);
            notice.swap(notice_);
            size.swap(size_);
            full.swap(full_);
            pointer = in_menu_;
            is_ = window.size(), highest_ = window.highest(width_of(form));
        }
        window.show_pointer(pointer);
        if (full) window.set_full_screen(*full);
        if (size) window.resize(size->first, size->second);
        if (text)
            window.set_title(*text);
        if (notice)
            window.set_notice(*notice);
        closed_ ? Sleep(5) : window.wait(100);
    }
}

} // namespace ae3
