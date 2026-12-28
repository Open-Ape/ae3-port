#include "window.h"

#include <windows.h>
#include <imm.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace renderer {

namespace {

constexpr UINT_PTR timer = 1;
constexpr const wchar_t* class_name = L"ae3_window";

RECT screen_of(HWND window, bool without_taskbar) {
    MONITORINFO info{};
    info.cbSize = sizeof info;
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info);
    return without_taskbar ? info.rcWork : info.rcMonitor;
}

} // namespace

struct Window::Procedure {
    static LRESULT CALLBACK call(HWND window, UINT what, WPARAM w, LPARAM l) {
        if (what == WM_NCCREATE)
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<const CREATESTRUCTW*>(l)->lpCreateParams));
        auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self || !self->window_) return DefWindowProcW(window, what, w, l);
        // An exception must not pass through Windows. pump() throws it again.
        try {
            return self->message(what, w, l);
        } catch (...) {
            if (!self->error_) self->error_ = std::current_exception();
            return 0;
        }
    }
};

Window::Window(const Options& options) : hidden_(options.hidden) {
    density_before_ = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSEXW kind{};
    kind.cbSize = sizeof kind;
    kind.lpfnWndProc = Procedure::call;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.hIcon = LoadIconW(kind.hInstance, MAKEINTRESOURCEW(1)); // the picture of the program; Windows takes its own if there is none
    kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    kind.lpszClassName = class_name; // no background brush: Windows would paint it between two pictures
    HWND made = nullptr;
    if (RegisterClassExW(&kind) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS)
        made = CreateWindowExW(0, class_name, options.title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                               CW_USEDEFAULT, nullptr, nullptr, kind.hInstance, this);
    if (!made) {
        SetThreadDpiAwarenessContext(static_cast<DPI_AWARENESS_CONTEXT>(density_before_));
        throw std::runtime_error("no window: error " + std::to_string(GetLastError()));
    }
    window_ = made;
    ImmAssociateContext(made, nullptr); // an input method, as for Japanese, would take the letters, and nobody writes a text here
    // Which screen it is on, and so its density, is only known now.
    const UINT density = GetDpiForWindow(made);
    RECT outside{0, 0, MulDiv(int(options.width), int(density), 96), MulDiv(int(options.height), int(density), 96)};
    AdjustWindowRectExForDpi(&outside, WS_OVERLAPPEDWINDOW, FALSE, 0, density);
    const RECT free = screen_of(made, true);
    const int width = std::min(outside.right - outside.left, free.right - free.left);
    const int height = std::min(outside.bottom - outside.top, free.bottom - free.top);
    SetWindowPos(made, nullptr, (free.left + free.right - width) / 2, (free.top + free.bottom - height) / 2, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    RECT inside{};
    GetClientRect(made, &inside);
    width_ = static_cast<std::uint32_t>(inside.right), height_ = static_cast<std::uint32_t>(inside.bottom);
}

Window::~Window() {
    set_notice({});
    const HWND window = window_;
    window_ = nullptr; // its last messages go to Windows
    DestroyWindow(window);
    SetThreadDpiAwarenessContext(static_cast<DPI_AWARENESS_CONTEXT>(density_before_));
}

void Window::show() {
    if (!hidden_) ShowWindow(window_, SW_SHOWNORMAL);
}

bool Window::pump() {
    MSG next;
    while (!closed_ && !error_ && PeekMessageW(&next, nullptr, 0, 0, PM_REMOVE)) {
        if (next.message == WM_QUIT) closed_ = true;
        TranslateMessage(&next);
        DispatchMessageW(&next);
    }
    if (error_) std::rethrow_exception(std::exchange(error_, nullptr));
    return !closed_;
}

void Window::wait(unsigned milliseconds) {
    MsgWaitForMultipleObjectsEx(0, nullptr, milliseconds, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

void Window::set_title(const std::wstring& title) { SetWindowTextW(window_, title.c_str()); }

// A window of Windows' own kind for texts. It belongs to the game's, so it is always above that one and goes away with it.
void Window::set_notice(const std::wstring& text) {
    if (text.empty()) {
        if (notice_) DestroyWindow(notice_);
        if (notice_font_) DeleteObject(notice_font_);
        notice_ = nullptr, notice_font_ = nullptr;
        return;
    }
    if (!notice_) {
        notice_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT, L"STATIC", L"", WS_POPUP | WS_DLGFRAME | SS_CENTER | SS_NOPREFIX, 0, 0, 1, 1,
                                  window_, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!notice_) return;
        NONCLIENTMETRICSW sizes{};
        sizes.cbSize = sizeof sizes;
        SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof sizes, &sizes, 0, GetDpiForWindow(window_));
        sizes.lfMessageFont.lfHeight = sizes.lfMessageFont.lfHeight * 3 / 2;
        notice_font_ = CreateFontIndirectW(&sizes.lfMessageFont);
        SendMessageW(notice_, WM_SETFONT, reinterpret_cast<WPARAM>(notice_font_), FALSE);
    }
    SetWindowTextW(notice_, text.c_str());
    place_notice();
    if (!hidden_ && !minimized_) ShowWindow(notice_, SW_SHOWNOACTIVATE);
}

void Window::place_notice() {
    if (!notice_) return;
    std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(notice_)) + 1, L'\0');
    text.resize(static_cast<std::size_t>(GetWindowTextW(notice_, text.data(), static_cast<int>(text.size()))));
    RECT inside{};
    GetClientRect(window_, &inside);
    POINT middle{inside.right / 2, inside.bottom / 2};
    ClientToScreen(window_, &middle);
    const int margin = GetDpiForWindow(window_) / 6;
    RECT size{0, 0, std::max<LONG>(inside.right * 3 / 4, 200), 0};
    const HDC surface = GetDC(notice_);
    const auto before = SelectObject(surface, notice_font_);
    DrawTextW(surface, text.c_str(), -1, &size, DT_CALCRECT | DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(surface, before);
    ReleaseDC(notice_, surface);
    const int width = size.right + 2 * margin, height = size.bottom + 2 * margin;
    SetWindowPos(notice_, nullptr, middle.x - width / 2, middle.y - height / 2, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(notice_, nullptr, TRUE);
}

Window::Place Window::ordinary() const {
    if (full_screen_) return before_;
    WINDOWPLACEMENT place{};
    place.length = sizeof place;
    GetWindowPlacement(window_, &place);
    const RECT& r = place.rcNormalPosition;
    return {r.left, r.top, r.right, r.bottom};
}

Window::Frame Window::frame() const {
    RECT frame{};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(window_));
    const RECT free = screen_of(window_, true);
    return {frame.right - frame.left, frame.bottom - frame.top, free.right - free.left, free.bottom - free.top};
}

void Window::change_form(double from, double to) {
    const Place r = ordinary();
    const Frame f = frame();
    const double height = r.bottom - r.top - f.height;
    if (height <= 0 || std::abs((r.right - r.left - f.width) / height / from - 1) > 0.02) return;
    set_inside(height * to, height, false);
}

void Window::resize(unsigned width, unsigned height) {
    const double density = GetDpiForWindow(window_) / 96.0;
    set_inside(width * density, height * density, true);
}

std::pair<unsigned, unsigned> Window::size() const {
    const Place r = ordinary();
    const Frame f = frame();
    const auto usual = [density = int(GetDpiForWindow(window_))](int n) { return static_cast<unsigned>(std::max(1, MulDiv(n, 96, density))); };
    return {usual(r.right - r.left - f.width), usual(r.bottom - r.top - f.height)};
}

unsigned Window::highest(double form) const {
    const Frame f = frame();
    const double height = std::min<double>(f.most_height - f.height, (f.most_width - f.width) / form);
    return static_cast<unsigned>(std::max(1.0, height * 96 / GetDpiForWindow(window_)));
}

// In pixels, or as much of it as the screen allows. `shows_it`: a maximized window becomes an ordinary one again.
void Window::set_inside(double width, double height, bool shows_it) {
    const Frame f = frame();
    const double part = std::min({1.0, (f.most_width - f.width) / width, (f.most_height - f.height) / height});
    const int wide = static_cast<int>(std::lround(width * part)) + f.width, high = static_cast<int>(std::lround(height * part)) + f.height;
    // Around the same middle, but on the screen. The places of ordinary windows count from the corner of the part without the taskbar.
    MONITORINFO info{};
    info.cbSize = sizeof info;
    GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &info);
    const int x0 = info.rcMonitor.left, y0 = info.rcMonitor.top;
    Place r = ordinary();
    r.left = std::clamp<int>((r.left + r.right - wide) / 2, x0, std::max(x0, x0 + f.most_width - wide));
    r.top = std::clamp<int>((r.top + r.bottom - high) / 2, y0, std::max(y0, y0 + f.most_height - high));
    r.right = r.left + wide, r.bottom = r.top + high;
    if (full_screen_) {
        before_ = r;
        before_.maximized = before_.maximized && !shows_it;
        return;
    }
    // As it is now, without becoming the window in front.
    WINDOWPLACEMENT place{};
    place.length = sizeof place;
    GetWindowPlacement(window_, &place);
    place.showCmd = static_cast<UINT>(!IsWindowVisible(window_)           ? SW_HIDE
                                      : IsIconic(window_)                 ? SW_SHOWMINNOACTIVE
                                      : IsZoomed(window_) && !shows_it    ? SW_SHOWMAXIMIZED
                                                                          : SW_SHOWNOACTIVATE);
    place.rcNormalPosition = {r.left, r.top, r.right, r.bottom};
    SetWindowPlacement(window_, &place);
}

void Window::show_pointer(bool show) {
    if (std::exchange(pointer_, show) == show) return;
    // Windows asks for the pointer only when the mouse moves.
    POINT at{};
    if (GetCursorPos(&at) && WindowFromPoint(at) == window_) SendMessageW(window_, WM_SETCURSOR, reinterpret_cast<WPARAM>(window_), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
}

void Window::fill_screen() {
    if (minimized_) return; // when it comes back
    const RECT all = screen_of(window_, false);
    SetWindowPos(window_, HWND_TOP, all.left, all.top, all.right - all.left, all.bottom - all.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);
}

// Without a border and as large as the screen. The desktop keeps its resolution and other windows stay reachable, and with
// a flip swap chain Windows then hands the picture to the screen without a copy.
void Window::set_full_screen(bool on) {
    if (on == full_screen_ || minimized_) return;
    const auto style = GetWindowLongPtrW(window_, GWL_STYLE);
    changing_ = true; // one picture at the end, not one for each step
    if (on) {
        before_ = ordinary();
        before_.maximized = (style & WS_MAXIMIZE) != 0;
        full_screen_ = true;
        SetWindowLongPtrW(window_, GWL_STYLE, style & ~LONG_PTR{WS_OVERLAPPEDWINDOW | WS_MAXIMIZE});
        fill_screen();
    } else {
        full_screen_ = false;
        SetWindowLongPtrW(window_, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        WINDOWPLACEMENT place{};
        place.length = sizeof place;
        place.showCmd = static_cast<UINT>(hidden_ ? SW_HIDE : before_.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
        place.rcNormalPosition = {before_.left, before_.top, before_.right, before_.bottom};
        SetWindowPlacement(window_, &place);
        SetWindowPos(window_, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    changing_ = false;
    if (events.draw) events.draw(true);
}

long long Window::message(unsigned what, unsigned long long w, long long l) {
    const auto draw = [this](bool needed) {
        if (events.draw && !changing_ && !closed_ && !error_) events.draw(needed);
    };
    const bool repeated = l & 1 << 30;
    switch (what) {
    case WM_CLOSE: closed_ = true; return 0; // destroyed by the destructor, after the swap chain
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
        ValidateRect(window_, nullptr);
        draw(true);
        return 0;
    case WM_SIZE:
        if (w == SIZE_MINIMIZED) {
            minimized_ = true;
            return 0;
        }
        width_ = LOWORD(l), height_ = HIWORD(l);
        // The screen may have changed in the meantime.
        if (minimized_.exchange(false) && full_screen_) fill_screen();
        place_notice();
        draw(true);
        return 0;
    case WM_MOVE: place_notice(); return 0;
    // While the user drags the frame or has a menu open, Windows runs a loop of its own and pump() does not return.
    case WM_ENTERSIZEMOVE:
    case WM_ENTERMENULOOP: SetTimer(window_, timer, USER_TIMER_MINIMUM, nullptr); return 0;
    case WM_EXITSIZEMOVE:
    case WM_EXITMENULOOP: KillTimer(window_, timer); return 0;
    case WM_TIMER: draw(false); return 0;
    case WM_DPICHANGED: // on a screen of another density: Windows proposes a place where the window looks as large as before
        if (full_screen_) fill_screen();
        else if (!changing_) { // the old place, taken again after the full screen, already is in pixels of its own screen
            const auto& r = *reinterpret_cast<const RECT*>(l);
            SetWindowPos(window_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if (full_screen_) fill_screen();
        if (events.screens_changed) events.screens_changed();
        return 0;
    case WM_SYSKEYDOWN:
        if (w == VK_F10 && !(l & (1 << 29))) { // Windows treats F10 alone as a system key.
            if (events.key) events.key(VK_F10, repeated);
            return 0;
        }
        if (w != VK_RETURN) break;
        if (!repeated) {
            set_full_screen(!full_screen_);
            if (events.full_screen) events.full_screen(full_screen_);
        }
        return 0;
    case WM_SYSCHAR:
        if (w == VK_RETURN) return 0; // Windows would sound a warning
        break;
    case WM_SYSCOMMAND:
        if ((w & 0xFFF0) == SC_KEYMENU && l != ' ') return 0; // Alt alone would stop everything until the next key
        break;
    case WM_SETCURSOR:
        if (!full_screen_ || pointer_ || LOWORD(l) != HTCLIENT) break;
        SetCursor(nullptr);
        return 1;
    case WM_KEYDOWN:
        if (w == VK_SHIFT) w = MapVirtualKeyW((l >> 16) & 255, MAPVK_VSC_TO_VK_EX);
        if (w == VK_CONTROL) w = l & (1 << 24) ? VK_RCONTROL : VK_LCONTROL;
        if (events.key) events.key(static_cast<unsigned>(w), repeated);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MOUSEMOVE:
    case WM_MOUSEWHEEL:
        if (events.mouse && pointer_)
            events.mouse(static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l)), what == WM_MOUSEWHEEL ? GET_WHEEL_DELTA_WPARAM(w) : 0,
                         what == WM_LBUTTONDOWN, what == WM_RBUTTONDOWN);
        return 0;
    default: break;
    }
    return DefWindowProcW(window_, what, w, l);
}

} // namespace renderer
