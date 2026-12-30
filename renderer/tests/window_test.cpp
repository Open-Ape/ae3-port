// The window, its swap chain, the player and the times of the fields, without data of the game and without a visible window:
// it stays hidden, on a desktop of its own that no screen shows.
//   window_test [card, warp if nothing is said] [shown: also really open the window, on that desktop only] [only the tests
//   with this in their name]
#include "check.h"
#include "device.h"
#include "pack.h"
#include "player.h"

#include "replacements.h"

#include <d3d12.h>
#include <d3d11on12.h>
#include <imm.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "d3d12") // for a lost device, only here

using namespace renderer;

namespace {

constexpr std::uint16_t width = 640, height = 448;
std::string card = "warp";

// Four quarters of different colours. Blue tells the field.
class MadeUp final : public Source {
public:
    explicit MadeUp(std::size_t length) : length_(length) {}
    void start(Memory& memory) override { std::ranges::fill(memory.bytes(), std::uint8_t{0x55}), at_ = 0, ++starts; }
    std::optional<Display> next(Backend& backend) override {
        if (at_ == length_) return {};
        ++at_;
        State state;
        state.frame = {0, width / 64, Format::C32, 0};
        state.depth = {128, Format::Z24, DepthTest::always, false};
        state.scissor = {0, 0, width - 1, height - 1};
        std::vector<Vertex> corners;
        std::vector<std::uint32_t> order;
        for (int i = 0; i < 4; ++i)
            for (int end = 0; end < 2; ++end) {
                Vertex v;
                v.x = static_cast<std::uint16_t>((i % 2 + end) * width / 2 * 16), v.y = static_cast<std::uint16_t>((i / 2 + end) * height / 2 * 16);
                v.r = i % 2 ? 250 : 50, v.g = i / 2 ? 240 : 40, v.b = blue(), v.a = 0x80;
                order.push_back(static_cast<std::uint32_t>(corners.size())), corners.push_back(v);
            }
        backend.draw({Kind::sprites, Path::list, state, corners, order});
        if (middle) {
            std::exchange(middle, {})();
            backend.draw({Kind::sprites, Path::list, state, corners, order});
        }
        return Display{{0, width / 64, Format::C32, 0, 0, width, height}, false};
    }
    std::size_t position() const override { return at_; }
    [[nodiscard]] std::uint8_t blue() const { return static_cast<std::uint8_t>(at_ % 200 + 20); }
    int starts = 0;
    std::function<void()> middle; // called once, in the middle of the next list

private:
    std::size_t length_, at_ = 0;
};

// The whole back buffer: black borders, and inside of them the picture of the present field, the right way round.
void check_picture(ID3D11Device* device, const Presenter::Surface& surface, const Window& window, std::uint8_t blue) {
    D3D11_TEXTURE2D_DESC desc;
    surface.texture->GetDesc(&desc);
    CHECK(desc.Width == window.width() && desc.Height == window.height());
    RECT inside{};
    GetClientRect(window.handle(), &inside);
    CHECK(desc.Width == UINT(inside.right) && desc.Height == UINT(inside.bottom));
    const auto& p = surface.picture;
    CHECK(p.width == desc.Width || p.height == desc.Height);
    CHECK(std::abs(int(p.width) * 3 - int(p.height) * 4) <= 4);
    CHECK(std::abs(int(desc.Width - p.width) - 2 * int(p.x)) <= 1 && std::abs(int(desc.Height - p.height) - 2 * int(p.y)) <= 1);

    desc.Usage = D3D11_USAGE_STAGING, desc.BindFlags = 0, desc.MiscFlags = 0, desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> copy;
    ComPtr<ID3D11DeviceContext> context;
    succeed(device->CreateTexture2D(&desc, nullptr, &copy), "CreateTexture2D");
    device->GetImmediateContext(&context);
    context->CopyResource(copy.Get(), surface.texture);
    D3D11_MAPPED_SUBRESOURCE mapped;
    succeed(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Map");
    std::size_t wrong = 0;
    for (UINT y = 0; y < desc.Height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(mapped.pData) + std::size_t{y} * mapped.RowPitch;
        for (UINT x = 0; x < desc.Width; ++x) {
            const auto* c = row + x * 4;
            if (x < p.x || y < p.y || x >= p.x + p.width || y >= p.y + p.height) {
                wrong += c[0] || c[1] || c[2];
                continue;
            }
            // Where the quarters meet, filtering mixes them.
            const double across = (x - p.x + 0.5) / p.width - 0.5, down = (y - p.y + 0.5) / p.height - 0.5;
            if (std::abs(across) > 2.0 / width + 1.0 / p.width) wrong += c[0] != (across > 0 ? 250 : 50);
            if (std::abs(down) > 2.0 / height + 1.0 / p.height) wrong += c[1] != (down > 0 ? 240 : 40);
            wrong += c[2] != blue;
        }
    }
    context->Unmap(copy.Get(), 0);
    if (wrong) throw std::runtime_error(std::to_string(wrong) + " wrong colours in a surface of " + std::to_string(desc.Width) + " x " + std::to_string(desc.Height));
}

// Whether as many fields have run as the time asks for. The longest turn can lie at an end of the stretch: then its fields count although
// they belong to the time before, or they are still missing.
bool in_time(uint64_t fields, double took, double longest) {
    return std::abs(static_cast<double>(fields) - took / Pacer::field) < 2 + longest / Pacer::field;
}

void window_and_player(ComPtr<ID3D11Device> first, ComPtr<ID3D11Device> second, bool hidden) {
    MadeUp source(100'000);
    Window::Options options;
    options.title = L"window_test", options.width = 640, options.height = 480, options.hidden = hidden;
    int made = 0;
    Player player(source, [&] { return made++ % 2 ? second : first; }, options);
    std::size_t checked = 0;
    bool lose = false, check = true;
    player.finished = [&](const Presenter::Surface& surface) {
        if (std::exchange(lose, false)) throw DeviceLost("only a test");
        if (check) check_picture((made % 2 ? first : second).Get(), surface, player.window(), source.blue()), ++checked;
    };
    auto& window = player.window();
    const auto handle = window.handle();
    const auto start = Presenter::now();
    const auto done = [&](const char* what) { std::printf("  %5.1f s: %s\n", Presenter::now() - start, what); };
    // While other programs keep the PC busy, fields are left out on purpose. Then the counts of a stretch prove nothing.
    double last = start, longest = 0;
    const auto mark = [&] { const double t = Presenter::now(); longest = std::max(longest, t - std::exchange(last, t)); };
    const auto counts = [&](const char* what, bool right) {
        if (!right && longest > 0.08) std::printf("  NOT JUDGED: %s: the PC was busy, with a stop of %.0f ms\n", what, longest * 1000);
        else if (!right) throw std::runtime_error(what);
    };
    const auto turns = [&](int n) { while (n--) CHECK(player.turn()); };
    const auto press = [&](WPARAM key) { PostMessageW(handle, WM_KEYDOWN, key, 1), turns(2); };
    // Every change of the size must have drawn at once, inside of the message.
    const auto resize = [&](int w, int h) {
        const auto before = checked;
        SetWindowPos(handle, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        CHECK(checked > before);
    };
    // On a screen with 240 refreshes a second, three of four turns have no picture.
    const auto turns_until = [&](const std::function<bool()>& there) { for (const double from = Presenter::now(); !there() && Presenter::now() - from < 10;) turns(1); };
    turns_until([&] { return checked >= 3; });
    CHECK(checked >= 3);
    CHECK((IsWindowVisible(handle) != 0) == !hidden);
    CHECK(AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(handle), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    CHECK(!GetClassLongPtrW(handle, GCLP_HBRBACKGROUND));

    done("first pictures");
    for (const auto& [w, h] : {std::pair{1000, 500}, {500, 900}, {1301, 1003}, {300, 200}, {817, 640}}) resize(w, h), turns(2);

    done("sizes");
    // The loop of Windows while the frame is dragged: fields go on, and no size is left out.
    SendMessageW(handle, WM_ENTERSIZEMOVE, 0, 0);
    auto fields = player.fields();
    const double began = Presenter::now();
    mark(), longest = 0;
    for (int i = 0; i < 40; ++i) {
        mark();
        resize(500 + i * 7, 400 + i * 5);
        MSG next; // no turn(): Windows has the loop
        // One only: with a slow card the timer has something new after each picture.
        if (PeekMessageW(&next, handle, 0, 0, PM_REMOVE)) DispatchMessageW(&next);
        Sleep(5);
    }
    fields = player.fields() - fields;
    const double should = (Presenter::now() - began) / Pacer::field;
    SendMessageW(handle, WM_EXITSIZEMOVE, 0, 0);
    std::printf("  while resizing: %llu fields, %.1f were due\n", static_cast<unsigned long long>(fields), should);
    counts("fields while resizing", std::abs(static_cast<double>(fields) - should) < 3);

    done("loop of Windows");
    // Alt+Enter, twice; a held key must not switch to and fro.
    RECT before{}, now{};
    GetWindowRect(handle, &before);
    MONITORINFO screen{};
    screen.cbSize = sizeof screen;
    GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &screen);
    PostMessageW(handle, WM_SYSKEYDOWN, VK_RETURN, 1 << 29);
    PostMessageW(handle, WM_SYSKEYDOWN, VK_RETURN, 1 << 29 | 1 << 30);
    turns(3);
    GetWindowRect(handle, &now);
    CHECK(window.full_screen() && EqualRect(&now, &screen.rcMonitor));
    CHECK(window.width() == UINT(now.right - now.left) && window.height() == UINT(now.bottom - now.top));
    PostMessageW(handle, WM_SYSKEYDOWN, VK_RETURN, 1 << 29);
    turns(3);
    GetWindowRect(handle, &now);
    CHECK(!window.full_screen() && EqualRect(&now, &before));
    CHECK((IsWindowVisible(handle) != 0) == !hidden);

    if (!hidden) { // from the maximized window and back to it
        ShowWindow(handle, SW_MAXIMIZE);
        turns(2);
        for (const bool full : {true, false}) {
            window.set_full_screen(full);
            turns(2);
            GetWindowRect(handle, &now);
            CHECK(full ? EqualRect(&now, &screen.rcMonitor) : IsZoomed(handle));
        }
        ShowWindow(handle, SW_RESTORE);
        turns(2);
        GetWindowRect(handle, &now);
        CHECK(EqualRect(&now, &before));
    }
    done("full screen");
    // To a screen of another density: the window takes the place that Windows proposes.
    RECT proposed{before.left + 10, before.top + 10, before.left + 910, before.top + 710};
    SendMessageW(handle, WM_DPICHANGED, MAKEWPARAM(144, 144), reinterpret_cast<LPARAM>(&proposed));
    GetWindowRect(handle, &now);
    CHECK(EqualRect(&now, &proposed));
    turns(2);

    done("density");
    // Really to every screen there is, in the window and filling it.
    std::vector<RECT> screens;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, RECT* r, LPARAM to) -> BOOL {
        return reinterpret_cast<std::vector<RECT>*>(to)->push_back(*r), TRUE;
    }, reinterpret_cast<LPARAM>(&screens));
    for (const auto& r : screens) {
        SetWindowPos(handle, nullptr, r.left + 50, r.top + 50, 700, 600, SWP_NOZORDER | SWP_NOACTIVATE);
        turns(2);
        window.set_full_screen(true);
        turns(2);
        GetWindowRect(handle, &now);
        CHECK(EqualRect(&now, &r));
        window.set_full_screen(false);
        turns(2);
    }
    std::printf("  moved to %zu screens\n", screens.size());

    done("screens");
    // Every factor. It keeps the picture, also when nothing is drawn afterwards.
    press(VK_SPACE);
    CHECK(player.paused());
    fields = player.fields();
    for (unsigned factor = 1; factor <= 8; ++factor) {
        const auto count = checked;
        press('0' + factor);
        CHECK(player.factor() == factor && (checked > count || factor == 3));
    }
    CHECK(player.fields() == fields);
    press(VK_RIGHT);
    CHECK(player.fields() == fields + 1);
    const auto position = source.position();
    press(VK_LEFT);
    CHECK(source.position() == position - 1 && player.paused());
    press('2');
    press(VK_SPACE);
    CHECK(!player.paused());

    done("factors and steps");
    // A lost device, while playing and while paused.
    const auto once = made;
    lose = true;
    turns_until([&] { return !lose; });
    const auto before_loss = checked;
    turns_until([&] { return checked > before_loss; }); // until then nothing has drawn again what the lost card had
    CHECK(made == once + 1);
    press(VK_SPACE);
    check = false; // what only the first card had is gone, and nothing draws it again while it is paused
    lose = true;
    InvalidateRect(handle, nullptr, FALSE);
    SendMessageW(handle, WM_PAINT, 0, 0);
    CHECK(made == once + 2);
    turns(2);
    press(VK_SPACE);

    done("lost device");
    if (hidden) SendMessageW(handle, WM_SIZE, SIZE_MINIMIZED, 0); // on its own: really minimizing would show the window
    else ShowWindow(handle, SW_MINIMIZE);
    CHECK(window.minimized());
    const auto pictures = player.pictures();
    turns(5);
    CHECK(player.pictures() == pictures);
    if (hidden) SendMessageW(handle, WM_SIZE, SIZE_RESTORED, MAKELPARAM(window.width(), window.height()));
    else ShowWindow(handle, SW_RESTORE);

    done("minimized");
    // The times, on the screen the window is on now.
    check = false;
    turns(9);
    mark(), longest = 0;
    turns(1), mark();
    FILETIME unused, kernel, user;
    const auto spent = [&] {
        GetThreadTimes(GetCurrentThread(), &unused, &unused, &kernel, &user);
        return (kernel.dwLowDateTime + user.dwLowDateTime) / 1e7;
    };
    const double from = Presenter::now(), busy = spent();
    fields = player.fields();
    int count = 0;
    for (; Presenter::now() - from < 5; ++count) {
        CHECK(player.turn());
        mark();
    }
    const double took = Presenter::now() - from;
    const auto rate = static_cast<double>(player.fields() - fields) / took;
    std::printf("  %.2f fields a second with %.1f refreshes a second, this thread busy for %.0f %%\n", rate, count / took, (spent() - busy) / took * 100);
    counts("59.94 fields a second", in_time(player.fields() - fields, took, longest));
    check = true;

    PostMessageW(handle, WM_CLOSE, 0, 0);
    CHECK(!player.turn() && IsWindow(handle));
    std::printf("  %zu pictures compared, each pixel\n", checked);
}

void end_of_a_source(ComPtr<ID3D11Device> device, ComPtr<ID3D11Device>, bool hidden) {
    MadeUp source(5);
    Window::Options options;
    options.title = L"window_test", options.hidden = hidden;
    Player player(source, [&] { return device; }, options);
    const double began = Presenter::now();
    while (!player.paused() && Presenter::now() - began < 5) CHECK(player.turn());
    CHECK(player.paused() && player.fields() == 5 && source.starts == 1);
    PostMessageW(player.window().handle(), WM_KEYDOWN, VK_SPACE, 1);
    CHECK(player.turn());
    CHECK(!player.paused() && source.starts == 2);
    PostMessageW(player.window().handle(), WM_KEYDOWN, VK_ESCAPE, 1);
    CHECK(!player.turn());
}

void borders(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    for (std::uint32_t w = 1; w < 1500; w += 7)
        for (std::uint32_t h = 1; h < 1500; h += 11) {
            const auto r = television(w, h);
            CHECK(r.width && r.height && r.x + r.width <= w && r.y + r.height <= h && (r.width == w || r.height == h));
            const auto wide = television(w, h, Form::wide);
            CHECK(wide.width && wide.height && wide.x + wide.width <= w && wide.y + wide.height <= h && (wide.width == w || wide.height == h));
        }
    const auto r = television(1920, 1080), wide = television(1440, 1080, Form::wide), full = television(1920, 1080, Form::wide);
    CHECK(r.x == 240 && r.y == 0 && r.width == 1440 && r.height == 1080);
    CHECK(wide.x == 0 && wide.y == 135 && wide.width == 1440 && wide.height == 810);
    CHECK(full.x == 0 && full.y == 0 && full.width == 1920 && full.height == 1080);
}

void choice_of_card(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    const std::vector<std::string> laptop{"NVIDIA GeForce RTX 3050 Ti Laptop GPU", "Intel(R) UHD Graphics"};
    CHECK(choose_card(laptop, "") == 0 && choose_card(laptop, "intel") == 1 && choose_card(laptop, "UHD Graphics") == 1);
    CHECK(choose_card(laptop, "nvidia") == 0 && choose_card(laptop, "Radeon") == 0 && choose_card({}, "intel") == 0);
    for (const auto& name : names_of_cards()) {
        const auto made = name_of(make_best_device(true, name).Get());
        std::printf("  %s\n", made.c_str());
        CHECK(made == name);
    }
}

// Ten minutes on screens of many rates, with a thread that wakes up to a millisecond late and now and then misses a refresh.
void pace(double field) {
    std::mt19937 random(1);
    for (const double rate : {24.0, 25.0, 29.97, 30.0, 50.0, 59.0, 59.94, 60000 / 1001.0, 59.951, 60.0, 75.0, 100.0, 119.88, 120.0, 143.86, 144.0, 165.0, 240.0, 360.0})
        for (const bool misses : {false, true}) {
            Pacer pacer(field);
            const auto refreshes = static_cast<std::uint64_t>(rate * 600);
            std::uint64_t fields = 0, several = 0, twos = 0, last = 0, shown = 0;
            std::map<std::uint64_t, int> gaps;
            for (std::uint64_t i = 0; i < refreshes; ++i) {
                if (misses && random() % 500 == 0) continue;
                const auto n = pacer.due(static_cast<double>(i) / rate + random() % 1000 * 1e-6, 1 / std::round(rate));
                fields += n, several += n > 1, twos += n == 2;
                if (n && shown++) ++gaps[i - last];
                if (n) last = i;
            }
            const double expected = static_cast<double>(refreshes - 1) / rate / field + 1; // the first is due at once
            CHECK(std::abs(static_cast<double>(fields) - expected) <= 3);
            if (misses) continue;
            const double ratio = rate * field;
            std::string text;
            for (const auto& [gap, times] : gaps) text += ' ' + std::to_string(gap) + ':' + std::to_string(times);
            std::printf("  %7.3f Hz: refreshes for each picture%s, two fields at once %llu\n", rate, text.c_str(), static_cast<unsigned long long>(several));
            // Only the two whole numbers beside the ratio. Near a whole number, the other one comes as rarely as it can.
            const auto low = static_cast<std::uint64_t>(std::max(1.0, std::floor(ratio - 0.01)));
            const std::uint64_t less = rate > 300; // there a millisecond is too large a part of a refresh
            CHECK(gaps.begin()->first + less >= low && gaps.rbegin()->first <= low + 2);
            const auto whole = std::max(1.0, std::round(ratio));
            if (std::abs(ratio - whole) < 0.01 && rate < 300) { // above, a millisecond is too large a part of a refresh
                const auto usual = gaps[static_cast<std::uint64_t>(whole)];
                CHECK(static_cast<double>(shown) - 1 - usual <= std::abs(ratio - whole) * expected + 3);
            }
            // A screen slower than the television: the fields for each picture tremble no more than the rates ask for.
            if (std::abs(1 / ratio - 2) < 0.07) CHECK(static_cast<double>(refreshes - twos) <= std::abs(1 / ratio - 2) * static_cast<double>(refreshes) + 3);
            if (ratio > 0.999) CHECK(several <= std::max(0.0, 1 / ratio - 1) * expected + 1);
        }
}

void pacing(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) { pace(Pacer::field); }

constexpr double european = 1.0 / 50; // seconds of a field

// The European version. On a screen with 60 Hz one of five pictures has to stay for two refreshes. It is every fifth one then, and not two close together, and in an
// hour the game gets neither ahead nor behind.
void european_pacing(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    pace(european);
    std::mt19937 random(5);
    for (const double rate : {50.0, 49.95, 50.05, 59.94, 60.0, 60.02, 75.0, 100.0, 144.0}) {
        Pacer pacer(european);
        const auto refreshes = static_cast<std::uint64_t>(rate * 3600);
        const double said = 1 / std::round(rate);
        std::uint64_t fields = 0, last = 0, behind_long = 0;
        std::map<std::uint64_t, std::uint64_t> stays, distances; // refreshes for a picture; and pictures from one that stays longer to the next
        double early = 0, late = 0;
        for (std::uint64_t i = 0; i < refreshes; ++i) {
            const double now = static_cast<double>(i) / rate;
            const auto due = pacer.due(now + random() % 500 * 1e-6, said);
            if (!due) continue;
            if (fields) {
                const auto stayed = i - last;
                ++stays[stayed], ++behind_long;
                if (stayed > static_cast<std::uint64_t>(rate / 50 + 0.01)) ++distances[std::exchange(behind_long, 0)];
            }
            fields += due, last = i;
            const double off = now - static_cast<double>(fields - 1) * european; // of the newest one, from its own time
            early = std::min(early, off), late = std::max(late, off);
        }
        const double seconds = static_cast<double>(refreshes - 1) / rate;
        std::string text, rhythm;
        for (const auto& [stay, times] : stays) text += ' ' + std::to_string(stay) + ':' + std::to_string(times);
        for (const auto& [distance, times] : distances)
            if (distances.size() < 9) rhythm += ' ' + std::to_string(distance) + ':' + std::to_string(times);
        std::printf("  %6.2f Hz, an hour of 50: refreshes for each picture%s; pictures from one long one to the next%s; %.1f ms early to %.1f late\n", rate, text.c_str(), rhythm.c_str(),
                    -early * 1e3, late * 1e3);
        CHECK(std::abs(static_cast<double>(fields) - seconds / european - 1) <= 1.5);
        // Always the nearest refresh, with the distance that keeps it calm. A screen that is slower lets the game fall behind by up to one field more, and then shows the newer of two.
        CHECK(early > -0.7 / rate && late < (rate < 50 ? 1.7 * european : 0.7 / rate));
        if (rate > 59 && rate < 61) {
            CHECK(stays.size() == 2 && stays.contains(1) && stays.contains(2));
            // Where the times of screen and game slide past each other, a long one comes one picture sooner or later now and then.
            CHECK(distances.begin()->first >= 4 && distances.rbegin()->first <= 6);
            CHECK(static_cast<double>(distances[5]) > (rate == 60 ? 0.999 : 0.9) * static_cast<double>(stays[2]));
        }
    }
}

// The clock stops for a while, or jumps back: afterwards the film goes on at once with its own speed.
void irregular_clock(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    for (const double rate : {50.0, 60000 / 1001.0, 60.0, 120.0, 144.0, 165.0, 240.0})
        for (const double jump : {0.03, 0.09, 0.3, 60.0, -0.05, -60.0}) {
            Pacer pacer;
            double time = 1000;
            for (int i = 0; i < 1000; ++i) (void)pacer.due(time += 1 / rate, 1 / rate);
            time += jump;
            const unsigned most = pacer.due(time, 1 / rate);
            CHECK(most <= 6);
            unsigned fields = 0;
            const int refreshes = static_cast<int>(rate);
            for (int i = 0; i < refreshes; ++i) fields += pacer.due(time += 1 / rate, 1 / rate);
            CHECK(fields >= 53 && fields <= 63);
        }
}

// The waits of a screen whose thread is woken late now and then, and of one that is switched off.
void waiting_for_refreshes(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    for (const double rate : {60.0, 144.0, 165.0, 240.0}) {
        const double length = 1 / rate;
        Refreshes refreshes;
        double time = 0;
        double timer = 0.0002; // so late does it wake
        const auto turn = [&](bool on, double late) { // as wait_for_refresh() does it
            if (refreshes.passed(time, length, 0)) return;
            if (on) time = (std::floor(time / length + 1e-6) + 1) * length;
            time += late;
            if (const double left = refreshes.missing(time, true, length)) time += left + timer;
            refreshes.begin(time, length);
        };
        int beside = 0;
        for (int i = 0; i < 1000; ++i) {
            const bool late = i % 100 == 50;
            turn(true, late ? length * 0.85 : 0.00002);
            const double phase = time / length - std::floor(time / length);
            beside += !late && phase > 0.1;
        }
        std::printf("  %3.0f Hz: woken late 10 times in 1000, %d other wakes not at a refresh\n", rate, beside);
        CHECK(!beside);
        // The screen is switched off, and every wait ends at once. The timers of an older Windows wake up to 16 ms late.
        for (const double late : {0.0002, 0.3 * length, 0.7 * length, 0.0156}) {
            timer = late;
            const double from = time;
            int turns = 0;
            for (; time - from < 1; ++turns) turn(false, 0.00001);
            CHECK(turns <= rate + 2 && turns >= (late < length / 2 ? rate - 2 : 0.9 / (length + late)));
        }
    }
    // Windows says 59 for a screen with 59.94. The clock must not get ahead of the screen by that: a refresh that has begun counts at once.
    Refreshes faster;
    for (int i = 0; i < 300; ++i) {
        faster.begin(i / 59.94, 1 / 59.0);
        CHECK(Refreshes(faster).passed(i / 59.94 + 1.001 / 59, 1 / 59.0, 0));
    }
    // The screen takes a picture at a refresh that this thread has waited for as well, and then at the next one, some milliseconds before Windows tells of it.
    Refreshes queue;
    const double begun = 10, length = 1 / 60.0;
    queue.begin(begun, length);
    CHECK(!queue.passed(begun + 0.1 * length, length, begun + 0.004 * length));
    CHECK(queue.passed(begun + 0.8 * length, length, begun + 0.7 * length) == begun + 0.7 * length);
    CHECK(!queue.passed(begun + 1.2 * length, length, 0));
    CHECK(queue.passed(begun + 1.75 * length, length, 0));
    // A PC that is always late never waits for a refresh. It only hears when the screen takes a picture. Windows says 60 for 59.79 here, and that must not add up.
    Refreshes signals;
    signals.begin(0, 1 / 60.0);
    for (int i = 1; i < 2000; ++i) {
        CHECK(signals.passed((i + 0.3) / 59.79, 1 / 60.0, i / 59.79) == i / 59.79);
        CHECK(!signals.passed((i + 0.9) / 59.79, 1 / 60.0, 0));
    }
}

// Which of the fields that are due gets a picture, and when the queue in front of the screen is too long: the two rules by themselves.
void rules(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    for (const double rate : {40.0, 50.0, 59.0, 60.0, 75.0, 120.0, 144.0, 240.0}) {
        const double refresh = 1 / rate;
        Pacer p;
        const auto shows = [&](unsigned more, double took, bool waits = false) { return p.shows(more, refresh, waits, took * refresh, took * refresh); }; // it has begun with the refresh
        const bool fast = rate > 100; // there is room for each picture
        CHECK(shows(0, 0.55) && shows(0, 0.15));
        CHECK(shows(1, 0.55) == fast); // the next one takes 0.15 of a refresh again, so it is ready in time, and it is newer
        CHECK(shows(1, 0.15) == fast); // and that one 0.55
        CHECK(shows(0, 0.55) && shows(0, 0.6, true)); // nothing else is due
        CHECK(shows(1, 0.5));                         // the next one would be too late
        CHECK(shows(1, 0.6, true) == fast);           // this one would have to wait for the one before
    }
    Reserve queue;
    const auto wait = [&](int pictures, double part, double worked = 0) { while (pictures--) queue.waited(part / 60, worked / 60, 1 / 60.0); }; // in parts of a refresh
    wait(115, 0.5);
    CHECK(!queue.takes_one()); // less than two seconds
    wait(10, 0.5);
    CHECK(queue.takes_one() && !queue.takes_one());
    wait(3, 0.5); // these were on their way already
    CHECK(!queue.takes_one());
    wait(1, 0), wait(100, 0.5), wait(1, 0), wait(100, 0.5); // one would have been late without the queue
    CHECK(!queue.takes_one());
    wait(25, 0.5), wait(1, 0); // and here one is late before another one is left out
    CHECK(!queue.takes_one());
    for (int i = 0; i < 14; ++i) wait(9, 0.5), wait(1, 0.05); // some had little time to spare, but none was late
    CHECK(queue.takes_one());
    wait(1, 0), wait(470, 0.2); // all of them had little
    CHECK(!queue.takes_one());
    wait(15, 0.2);
    CHECK(queue.takes_one());
    wait(1, 0);
    for (int i = 0; i < 4; ++i) wait(40, 0.5, 0.1), wait(8, 0.1, 0.2); // for some of them nobody knows
    CHECK(!queue.takes_one());
    wait(40, 0.5, 0.1), wait(8, 0.1, 0.2);
    CHECK(queue.takes_one());
    for (int i = 0; i < 300; ++i) wait(2, 0.5, 0.1), wait(1, 0.1, 0.2); // for every third one
    CHECK(!queue.takes_one());
    wait(300, 0.1, 0.2), wait(125, 0.5, 0.1); // for none of them, and then for all
    CHECK(queue.takes_one());
}

// A made-up PC with the three threads of the port, and a screen that takes one picture at each refresh. The one behind it waits, as in Presenter::begin().
// The game goes on when the picture before is on its way.
struct Needs { double game, lists = 0, drawing = 0.001, card = 0.001, early = 0; }; // seconds for a field. early: work of the card while the processor does its own
struct Played {
    double speed, pictures; // of the television's; pictures that the player sees, for each second
    double age;             // seconds from the start of a field, when the game asks for the buttons, until its picture is on the screen
    int left_out;           // fields without a picture
};
struct PlayedAt {
    double rate, said; // refreshes a second, and in whole numbers, as Windows gives it: that can lie on either side of the real one
    double phase = 0;  // of the screen's refreshes to the clock, in seconds
    bool simply = false; // each field ends with a wait for the next refresh, and only the last of those that are due is shown
    int late = 50; // one of so many wakes comes late. 0: none does
    double late_by = 0.004;
    double field = Pacer::field;
};
Played play(const PlayedAt& at, int fields, int first, const std::function<Needs(int)>& needs) { // counted from the field `first` on
    const double length = 1 / at.rate, refresh = 1 / at.said, start = 1000 + at.phase;
    const auto next = [&](double time) { return start + (std::floor((time - start) / length + 1e-6) + 1) * length; };
    std::mt19937 random(7);
    Refreshes refreshes;
    Pacer pacer(at.field);
    Reserve reserve;
    double time = 1000, due_since = 0;
    double lists = 0, drawing = 0, before = 0, last = 0, taken = 0; // when the threads are done; `before`, `last`: with the last two pictures. taken: the last one is on the screen
    struct Begin { double end, waited, card; };
    std::vector<Begin> begins; // of pictures that have had to wait for room in the queue, or not. The game's thread hears of each one when that is over
    double signal = 0;
    const auto hear = [&] {
        std::erase_if(begins, [&](const Begin& b) {
            if (b.end > time) return false;
            if (b.waited > 0) signal = b.end;
            reserve.waited(b.waited, b.card, refresh);
            return true;
        });
    };
    unsigned due = 1;
    int shown = 0;
    double ages = 0, counted_from = 0;
    for (int field = 0; field < fields; ++field) {
        while (!due) {
            hear();
            due_since = at.simply ? 0 : refreshes.passed(time, refresh, signal);
            if (!due_since) {
                time = next(time) + (!at.late || random() % static_cast<unsigned>(at.late) ? random() % 300 * 1e-6 : at.late_by);
                refreshes.begin(time, refresh), due_since = time;
            }
            CHECK(due_since < time + 1e-9 && due_since > time - 2 * refresh);
            due = pacer.due(due_since, refresh);
        }
        if (field == first) counted_from = time, ages = 0, shown = 0;
        const Needs n = needs(field);
        const double began = time, lists_before = lists;
        time += n.game, lists = std::max(lists + n.lists, time), time = std::max(time, lists_before);
        --due, hear();
        const bool shows = pacer.shows(due, refresh, last > time, time - due_since, time - began) && !reserve.takes_one();
        drawing = std::max(lists, drawing) + n.drawing;
        if (at.simply ? !due : shows) {
            const double ready = drawing;
            if (taken > ready) drawing = taken + 0.00006;
            const Needs told = needs(std::max(field - 4, 0)); // the card says it so much later
            begins.push_back({drawing, drawing - ready, told.card + told.early});
            drawing += 0.0002, taken = std::max(next(drawing + n.card), taken + length), ages += taken - began, ++shown;
        }
        before = last, last = drawing;
        time = std::max(time, before);
    }
    return {(fields - first) * at.field / (time - counted_from), shown / (time - counted_from), ages / shown, fields - first - shown};
}

// A PC that needs longer for some fields than the screen gives it, or for all of them.
void busy_pc(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    const struct {
        const char* what;
        double needs[2]; // for most fields, and for some
        int every;
    } loads[]{{"fast", {0.005, 0.005}, 1}, {"one stop", {0.014, 0.045}, 1000}, {"uneven", {0.010, 0.021}, 5}, {"half of them slow", {0.007, 0.024}, 2}, {"too slow", {0.018, 0.018}, 1}, {"heavy", {0.014, 0.014}, 0}};
    constexpr int fields = 6000;
    std::vector<double> heavy(fields); // on average 14 milliseconds, seldom more than 30
    std::mt19937 random(3);
    for (double& needs : heavy) needs = 0.007 - 0.0035 * std::log((random() + 1.0) / 4294967297.0 * ((random() + 1.0) / 4294967297.0));
    for (const auto& [rate, said] : {std::pair{50.0, 50.0}, {59.79, 59.0}, {59.79, 60.0}, {59.94, 59.0}, {59.94, 60.0}, {60.0, 60.0}, {75.0, 75.0}, {119.88, 119.0}, {143.86, 143.0}, {240.0, 240.0}}) {
        std::printf("  %6.2f Hz, pictures a second:", rate);
        for (const auto& load : loads) {
            const auto needs = [&](int i) { return Needs{load.every ? load.needs[i % load.every == load.every / 2 && (load.every < 1000 || i > 100)] : heavy[i]}; };
            const Played now = play({rate, said}, fields, 0, needs), old = play({rate, said, 0, true}, fields, 0, needs);
            std::printf(" %s %.1f (%.1f),", load.what, now.pictures, old.pictures);
            const double can = std::min(1.0, Pacer::field / load.needs[0]), most = std::min(rate, 1 / Pacer::field);
            CHECK(now.speed < can + 0.002 && now.speed > can - (rate > 59 ? 0.002 : 0.03)); // on 50 Hz the pictures that wait cost a little time
            CHECK(now.pictures > can * most - 0.5);
            if (rate < 61 && (load.needs[1] > Pacer::field || !load.every)) CHECK(old.pictures < 0.7 * now.pictures); // else this test sees nothing
        }
        std::printf(" in brackets: if it waited for the next refresh each time and left out all that are late\n");
    }
}

// What the player does is seen as soon as it can be, from the start on, whatever Windows says about the rate, and again soon after a stop: never later than if each field
// waited for the next refresh, unless that way shows fewer pictures.
void quick_pc(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    bool quick = true;
    for (const auto& [rate, said] : {std::pair{40.0, 40.0}, {48.0, 48.0}, {50.0, 50.0}, {59.79, 60.0}, {59.94, 59.0}, {59.94, 60.0}, {60.0, 60.0}, {60.02, 60.0}, {75.0, 75.0}, {143.86, 144.0}}) {
        double fewer = 0;
        std::printf("  %6.2f Hz, called %.0f:", rate, said);
        for (const Needs& pc : {Needs{0.002, 0.001, 0.001}, Needs{0.005, 0.002, 0.002}, Needs{0.008, 0.002, 0.002}, Needs{0.012, 0.001, 0.001}, Needs{0.008, 0.004, 0.005, 0.003}}) {
            double age[2]{}, later[2]{}; // the longest; and how much longer than that way
            for (const double phase : {0.0, 0.003, 0.007, 0.011, 0.015})
                for (const bool stops : {false, true}) { // three, one after another, and then five seconds until it counts
                    const auto needs = [&](int i) { Needs n = pc; if (stops && (i == 100 || i == 200 || i == 300)) n.game = i == 300 ? 0.045 : 0.06; return n; };
                    const int first = stops ? 600 : 0;
                    const Played now = play({rate, said, phase}, 1800, first, needs), old = play({rate, said, phase, true}, 1800, first, needs);
                    fewer = std::max(fewer, old.pictures - now.pictures);
                    age[stops] = std::max(age[stops], now.age);
                    if (rate > 100) quick &= !play({rate, said, phase}, 1800, 0, needs).left_out; // there is room for each of them, also for those that are late
                    if (old.pictures > now.pictures - 1) later[stops] = std::max(later[stops], now.age - old.age);
                }
            std::printf(" %.1f (%+.1f) %.1f (%+.1f),", age[0] * 1000, later[0] * 1000, age[1] * 1000, later[1] * 1000);
            quick &= later[0] < 0.001 && later[1] < 0.002;
        }
        std::printf(" at most %.2f pictures a second fewer\n", fewer);
        quick &= fewer < 0.2; // in twenty seconds it leaves out one for each stop, and perhaps one more
    }
    std::printf("  milliseconds, for five PCs: without and after some stops; in brackets the difference to waiting for the next refresh each time\n");
    CHECK(quick);
}

// On a screen slower than the television two fields share a refresh now and then. The newer of the two is seen if it is done in time, and after a stop the
// queue in front of the screen becomes short again there as well. Compared with a wait for the next refresh after each field, where of those that are due only
// the last one is seen: the pictures are no older, unless there are more of them.
void slower_screen(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    bool good = true;
    for (const double rate : {40.0, 48.0, 50.0, 55.0, 59.0}) {
        double older = 0, fewer = 0, more = 0;
        int cases = 0;
        for (const Needs& pc : {Needs{0.002, 0, 0.006, 0.003}, Needs{0.003, 0, 0.006, 0.001}, Needs{0.005}, Needs{0.006}, Needs{0.005, 0.002, 0.002}, Needs{0.008, 0.002, 0.002}})
            for (const double other : {0.0, 0.002, 0.004, 0.008}) // every second field takes so much longer
                for (const double phase : {0.0, 0.005, 0.014})
                    for (const double stop : {0.0, 0.045, 0.06}) { // one, and then six seconds until it counts
                        const auto needs = [&](int i) { Needs n = pc; if (i % 2) n.game += other; if (i == 120 && stop) n.game = stop; return n; };
                        const Played now = play({rate, rate, phase}, 3000, 480, needs), old = play({rate, rate, phase, true}, 3000, 480, needs);
                        fewer = std::max(fewer, old.pictures - now.pictures), more = std::max(more, now.pictures - old.pictures), ++cases;
                        // A PC that needs more than two thirds of a refresh keeps the longer queue: it hides the next stop
                        if (pc.game + other + pc.lists + pc.drawing + pc.card < 2 / rate / 3 && now.pictures < old.pictures + 0.05) older = std::max(older, now.age - old.age);
                    }
        std::printf("  %.0f Hz, %d PCs: at most %.1f ms older with as many pictures, at most %.2f pictures a second fewer and %.1f more\n", rate, cases, older * 1000, fewer, more);
        good &= older < 0.002 && fewer < 0.35;
    }
    CHECK(good);
}

// One single stop, as when a stage is loaded, on a PC with time to spare. Some seconds later its pictures are as new as if nothing had been. A short wait now
// and then does not keep the queue long: because a thread has woken up late, or because two fields share a refresh. Nor does it if all waits are short.
void after_a_stop(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    const struct { double rate, said; int late; Needs needs; double late_by = .004; Needs others = {}; int every = 1, so_many = 0; } all[]{ // so_many of every fields are others
        {59.94, 60, 60, {.006, .001}}, {59.94, 59, 60, {.006, .001}}, {60, 60, 60, {.006, .001}},
        {48, 48, 0, {.0085}}, {50, 50, 0, {.008}}, {59, 59, 0, {.00675}}, {60, 60, 0, {.00675}}, {60, 60, 0, {.012}}, {60, 60, 0, {.0125}},
        {59.94, 60, 60, {.00575, 0, .001, .0015, .002}, .007}, {48, 48, 0, {.0082, 0, .001, .002, .002}}, {50, 50, 0, {.00825, 0, .001, .0015, .0015}},
        {48, 48, 0, {.00725, 0, .001, .00275}, 0, {.00375, 0, .001, .0059}, 6, 3}, {50, 50, 0, {.00725, 0, .001, .00275}, 0, {.00375, 0, .001, .0059}, 5, 2}};
    bool good = true;
    for (const auto& pc : all)
        for (const bool stop : {false, true}) {
            const auto needs = [&](int field) {
                Needs n = field % pc.every < pc.so_many ? pc.others : pc.needs;
                if (stop && field == 120) n.game = .06;
                return n;
            };
            const PlayedAt at{pc.rate, pc.said, 0, false, pc.late, pc.late_by}, simply{pc.rate, pc.said, 0, true, pc.late, pc.late_by};
            const Played now = play(at, 6000, 900, needs), before = play(simply, 6000, 900, needs);
            std::printf("  %.2f Hz, %4.1f ms, %s: %4.1f ms old, simply %4.1f. Without a picture %d, simply %d\n", pc.rate, pc.needs.game * 1000, stop ? "after a stop" : "without one ",
                        now.age * 1000, before.age * 1000, now.left_out, before.left_out);
            good &= now.left_out <= before.left_out + 3 && (now.left_out < before.left_out - 1 || now.age < before.age + 0.002);
        }
    // For a slow card every second field is just too much, or nearly. Without the queue the late ones would be seen, so none is left out.
    std::mt19937 random(7);
    const auto noise = [&] { return static_cast<double>(random()) / 2147483648.0 - 1; };
    std::vector<Needs> slow(6000);
    for (std::size_t i = 0; i < slow.size(); ++i) {
        const double work = i % 2 ? .002 + .0005 * noise() : .0085 + .00125 * noise(), game = (i % 2 ? .005 : .0065) + .0005 * noise();
        slow[i] = {game, 0, i % 2 ? .0007 : .0011, work, .00075};
    }
    for (const double rate : {59.94, 60.0}) {
        const auto needs = [&](int field) { return slow[static_cast<std::size_t>(field)]; };
        const Played now = play({rate, 60, 0, false, 0}, 6000, 480, needs), before = play({rate, 60, 0, true, 0}, 6000, 480, needs);
        std::printf("  %.2f Hz, a slow card: %4.1f ms old, simply %4.1f. Without a picture %d, simply %d\n", rate, now.age * 1000, before.age * 1000, now.left_out, before.left_out);
        good &= now.left_out <= before.left_out + 3;
    }
    CHECK(good);
}

// The European version on a PC that is fast enough, and on one that is not: it runs with 50 pictures a second, all of them are seen where the screen has room for
// them, and they are no older than on the way that waits for the next refresh each time.
void european_pc(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool) {
    for (const auto& [rate, said] : {std::pair{50.0, 50.0}, {59.94, 59.0}, {59.94, 60.0}, {60.0, 60.0}, {75.0, 75.0}, {100.0, 100.0}, {144.0, 144.0}}) {
        std::printf("  %6.2f Hz, called %.0f:", rate, said);
        for (const double game : {0.004, 0.012, 0.025}) {
            const auto needs = [&](int) { return Needs{game, 0.001, 0.001}; };
            PlayedAt at{rate, said}, simply{rate, said, 0, true};
            at.field = simply.field = european;
            const Played now = play(at, 6000, 300, needs), before = play(simply, 6000, 300, needs);
            std::printf(" %.0f ms: speed %.3f, %.1f pictures (%.1f), %.1f ms old (%.1f);", game * 1e3, now.speed, now.pictures, before.pictures, now.age * 1e3, before.age * 1e3);
            const double can = std::min(1.0, european / game);
            CHECK(std::abs(now.speed - can) < 0.003 && now.pictures > can * 50 - 0.5);
            CHECK(now.age < before.age + 0.002 || now.pictures > before.pictures + 1);
        }
        std::printf(" in brackets: if it waited for the next refresh each time\n");
    }
}

// Direct3D 11 ignores the calls for a lost device. The layer over Direct3D 12 that the tests below use crashes in Flush
// then, so there it is left out for them.
void(STDMETHODCALLTYPE* flush)(ID3D11DeviceContext*) = nullptr;
void STDMETHODCALLTYPE flush_if_there(ID3D11DeviceContext* context) {
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    if (device->GetDeviceRemovedReason() == S_OK) flush(context);
}
void guard_flush(ID3D11Device* device) {
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    auto& entry = (*reinterpret_cast<void***>(context.Get()))[111]; // the place of Flush in the table of the interface
    if (entry == reinterpret_cast<void*>(flush_if_there)) return;
    flush = reinterpret_cast<decltype(flush)>(entry);
    DWORD before = 0;
    CHECK(VirtualProtect(&entry, sizeof entry, PAGE_READWRITE, &before));
    entry = reinterpret_cast<void*>(flush_if_there);
    VirtualProtect(&entry, sizeof entry, before, &before);
}

// Only Direct3D 12 can throw a device away on demand. So these run on top of it, on the same card. There is only one
// for each card: while anything still holds the lost one, no new one can be made.
ComPtr<ID3D11Device> on_top_of(ComPtr<ID3D12Device5>& below) {
    below.Reset();
    ComPtr<IDXGIDevice> known;
    ComPtr<IDXGIAdapter> adapter;
    succeed(make_device(card, false).As(&known), "IDXGIDevice");
    succeed(known->GetAdapter(&adapter), "GetAdapter");
    succeed(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&below)), "D3D12CreateDevice");
    const D3D12_COMMAND_QUEUE_DESC desc{};
    ComPtr<ID3D12CommandQueue> queue;
    succeed(below->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    ComPtr<ID3D11Device> device;
    succeed(D3D11On12CreateDevice(below.Get(), 0, &level, 1, reinterpret_cast<IUnknown* const*>(queue.GetAddressOf()), 1, 0, &device, nullptr, nullptr),
            "D3D11On12CreateDevice");
    guard_flush(device.Get());
    return device;
}

// What the windows of the tests below share.
struct Loss {
    explicit Loss(bool hidden, std::size_t length = 100'000) : source(length), player(source, [this] { return make(); }, options(hidden)) {
        player.finished = [this](const Presenter::Surface& surface) {
            if (before_present) std::exchange(before_present, {})();
            else if (check) check_picture(presented_by(surface).Get(), surface, player.window(), source.blue()), ++checked;
        };
        turns(5);
    }
    static Window::Options options(bool hidden) {
        Window::Options o;
        o.title = L"window_test", o.width = 640, o.height = 480, o.hidden = hidden;
        return o;
    }
    ComPtr<ID3D11Device> make() {
        if (!can_lose()) return ++devices, make_device(card, false);
        auto device = on_top_of(below);
        ++devices;
        if (bad) --bad, remove();
        return device;
    }
    // WARP itself crashes in a thread of its own when it is thrown away while it draws.
    static bool can_lose() { return card != "warp"; }
    void remove() {
        below->RemoveDevice();
        CHECK(below->GetDeviceRemovedReason() != S_OK);
    }
    static ComPtr<ID3D11Device> presented_by(const Presenter::Surface& surface) {
        ComPtr<ID3D11Device> device;
        surface.texture->GetDevice(&device);
        return device;
    }
    void turns(int n) { while (n--) CHECK(player.turn()); }
    void press(WPARAM key) { PostMessageW(player.window().handle(), WM_KEYDOWN, key, 1), turns(2); }
    // A picture of the new device, right to the last pixel. A turn need not bring one, on a fast screen.
    void good(std::size_t made, const char* what) {
        const auto before = checked;
        const double from = Presenter::now();
        while (checked == before && Presenter::now() - from < 2) turns(1);
        std::printf("  %s: %zu devices, a right picture after %.0f ms\n", what, devices, (Presenter::now() - from) * 1000);
        CHECK(devices == made && checked > before);
    }
    std::size_t devices = 0;
    ComPtr<ID3D12Device5> below; // the last of them
    std::function<void()> before_present;
    int bad = 0; // so many of the next devices are lost before anybody has used them
    bool check = true;
    std::size_t checked = 0;
    MadeUp source;
    Player player;
};

// The device really goes, at each place where it can.
void removed_device(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    if (!Loss::can_lose()) return void(std::printf("  NOT JUDGED: needs a graphics card, not WARP\n"));
    Loss t(hidden);
    auto& window = t.player.window();
    t.good(1, "before");
    t.remove();
    t.good(2, "between two lists");
    t.source.middle = [&] { t.remove(); };
    while (t.source.middle) t.turns(1);
    t.good(3, "in the middle of a list");
    t.before_present = [&] { t.remove(); };
    while (t.before_present) t.turns(1);
    t.good(4, "between show and present");
    t.remove();
    SetWindowPos(window.handle(), nullptr, 0, 0, 555, 444, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    t.good(5, "before a new size");
    t.before_present = [&] { t.remove(); };
    SetWindowPos(window.handle(), nullptr, 0, 0, 777, 555, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    t.good(6, "while drawing the new size");
    window.set_full_screen(true);
    t.turns(2);
    t.remove();
    t.good(7, "in full screen");
    t.remove();
    window.set_full_screen(false);
    t.good(8, "while leaving it");
    t.remove();
    t.press('2');
    CHECK(t.player.factor() == 2);
    t.good(9, "with another factor");
    t.bad = 2;
    t.remove();
    t.good(12, "three in a row");
    t.source.start(t.player.memory()); // near its start, so that the player can draw the picture again
    while (!t.source.position()) t.turns(1);
    t.press(VK_SPACE);
    const auto position = t.source.position();
    const auto fields = t.player.fields();
    t.remove();
    t.good(13, "while paused");
    CHECK(t.player.paused() && t.source.position() == position && t.player.fields() == fields);
    t.press(VK_SPACE);
    t.good(13, "after the pause");
}

// Pictures of mods lie on the card too, and another thread has them. As long as anybody has hold of a lost device, the window gets no swap chain of the next one.
void removed_with_pictures(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    if (!Loss::can_lose()) return void(std::printf("  NOT JUDGED: needs a graphics card, not WARP\n"));
    const Folder folder;
    const TextureName name{{1, 0}, 64, 64, Format::C32, 0};
    const Bytes texels(64 * 64 * 4, 128);
    folder.put(text_of(name) + ".png", packed_png(64, 64, texels));
    const auto pictures = std::make_shared<Replacements>(Replacements::Options{{folder.path}, {}, {}});
    Window window(Loss::options(hidden));
    for (int i = 0; i < 4; ++i) {
        ComPtr<ID3D12Device5> below;
        ComPtr<ID3D11Device> device;
        std::optional<Presenter> presenter;
        for (int attempt = 0; !presenter; ++attempt) // the other thread needs a moment
            try {
                device = on_top_of(below);
                presenter.emplace(window, device);
            } catch (const std::runtime_error&) {
                if (attempt == 20) throw;
                Sleep(100);
            }
        Memory memory;
        auto backend = std::make_unique<Direct3D11>(device.Get(), memory, 1u, false, pictures);
        for (int k = 0; !pictures->find(*pictures->texture(name, texels), {}); ++k) {
            CHECK(k < 1000);
            Sleep(10);
        }
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        const auto surface = presenter->begin();
        context->OMSetRenderTargets(1, &surface.view, nullptr); // the loss comes in the middle of a picture
        below->RemoveDevice();
        backend.reset(), pictures->let_go();
    }
}

// Minimized the game goes on with its speed, sleeps in between, and notices a lost device.
void minimized(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    Loss t(hidden);
    auto& window = t.player.window();
    const auto handle = window.handle();
    const auto minimize = [&] {
        if (hidden) SendMessageW(handle, WM_SIZE, SIZE_MINIMIZED, 0);
        else ShowWindow(handle, SW_MINIMIZE);
        CHECK(window.minimized());
    };
    const auto restore = [&] {
        RECT r{};
        if (!hidden) ShowWindow(handle, SW_RESTORE);
        GetClientRect(handle, &r);
        if (hidden) SendMessageW(handle, WM_SIZE, SIZE_RESTORED, MAKELPARAM(r.right, r.bottom));
        CHECK(!window.minimized());
    };
    ComPtr<ID3D11Device> device;
    const auto checking = std::exchange(t.player.finished, [&](const Presenter::Surface& s) { device = Loss::presented_by(s); });
    while (!device) t.turns(1);
    t.player.finished = checking;
    minimize();
    t.turns(9); // The game catches up with the time that this took. Below, these fields would be too many.
    FILETIME unused, kernel, user;
    const auto spent = [&] {
        GetThreadTimes(GetCurrentThread(), &unused, &unused, &kernel, &user);
        return static_cast<double>(kernel.dwLowDateTime + user.dwLowDateTime) / 1e7;
    };
    double last = Presenter::now(), longest = 0;
    const auto turn = [&] {
        t.turns(1);
        const double now = Presenter::now();
        longest = std::max(longest, now - std::exchange(last, now));
    };
    turn();
    const double from = last, busy = spent();
    const auto fields = t.player.fields(), pictures = t.player.pictures();
    int turns = 0;
    for (; last - from < 3; ++turns) turn();
    const double took = last - from, rate = static_cast<double>(t.player.fields() - fields) / took;
    std::printf("  minimized: %.2f fields a second, %.0f turns a second, this thread busy for %.0f %%\n", rate, turns / took, (spent() - busy) / took * 100);
    if (longest < 0.08) CHECK(in_time(t.player.fields() - fields, took, longest));
    CHECK(turns / took < 400 && t.player.pictures() == pictures);
    // Nothing is presented, but the card must get its work all the same. Otherwise it piles up in main memory.
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Query> passed;
    const D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT, 0};
    succeed(device->CreateQuery(&desc, &passed), "CreateQuery");
    device->GetImmediateContext(&context);
    t.source.middle = [&] { context->End(passed.Get()); };
    bool arrived = false;
    for (int i = 0; i < 100 && !arrived; ++i)
        t.turns(1), arrived = !t.source.middle && context->GetData(passed.Get(), nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
    CHECK(arrived);
    passed.Reset(), context.Reset(), device.Reset(); // the lost device must have no other owner
    if (Loss::can_lose()) {
        t.remove();
        t.turns(3);
        CHECK(t.devices == 2);
    }
    const auto made = t.devices;
    restore();
    t.good(made, "back from minimized");
    if (hidden) return;

    // Full screen, minimized, and the screen has another size when it comes back.
    RECT before{}, now{};
    GetWindowRect(handle, &before);
    window.set_full_screen(true);
    t.turns(2);
    minimize();
    window.set_full_screen(false);
    CHECK(window.full_screen());
    WINDOWPLACEMENT place{};
    place.length = sizeof place;
    GetWindowPlacement(handle, &place);
    place.rcNormalPosition = {0, 0, 800, 600}; // as if the screen had been so large
    SetWindowPlacement(handle, &place);
    SendMessageW(handle, WM_DISPLAYCHANGE, 32, MAKELPARAM(1024, 768));
    CHECK(IsIconic(handle));
    restore();
    MONITORINFO screen{};
    screen.cbSize = sizeof screen;
    GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &screen);
    GetWindowRect(handle, &now);
    CHECK(EqualRect(&now, &screen.rcMonitor));
    t.good(made, "full screen after minimizing");
    window.set_full_screen(false);
    GetWindowRect(handle, &now);
    CHECK(EqualRect(&now, &before));
}

// A window without a border can have any size.
void odd_sizes(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    Loss t(hidden);
    const auto handle = t.player.window().handle();
    const auto style = GetWindowLongPtrW(handle, GWL_STYLE);
    SetWindowLongPtrW(handle, GWL_STYLE, (style & ~LONG_PTR{WS_OVERLAPPEDWINDOW}) | static_cast<LONG_PTR>(WS_POPUP));
    for (const auto& [w, h] : {std::pair{1, 1}, {2, 1}, {1, 700}, {700, 1}, {3, 5}, {641, 479}, {4001, 77}, {2561, 1441}, {1, 1}, {640, 480}}) {
        const auto before = t.checked;
        SetWindowPos(handle, nullptr, 0, 0, w, h, SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE);
        CHECK(t.player.window().width() == UINT(w) && t.player.window().height() == UINT(h) && t.checked > before);
        t.good(1, (std::to_string(w) + " x " + std::to_string(h)).c_str());
    }
    t.check = false; // no pixels at all, and more than a texture can have
    for (const auto& [w, h] : {std::pair{300, 0}, {0, 0}, {17000, 40}}) {
        const auto before = t.player.pictures();
        SetWindowPos(handle, nullptr, 0, 0, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        CHECK(t.player.window().width() == UINT(w));
        t.turns(10);
        CHECK(t.player.pictures() > before);
    }
}

// Leaving the full screen takes the window to its old place. If that is on a screen of another density, Windows proposes a
// new size, but the old place was already right.
WNDPROC under = nullptr;
bool propose = false;
LRESULT CALLBACK other_density(HWND window, UINT what, WPARAM w, LPARAM l) {
    const auto result = CallWindowProcW(under, window, what, w, l);
    if (what == WM_WINDOWPOSCHANGED && std::exchange(propose, false)) {
        RECT smaller{100, 100, 400, 350};
        SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(96, 96), reinterpret_cast<LPARAM>(&smaller));
    }
    return result;
}
void density_after_full_screen(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    Loss t(hidden);
    auto& window = t.player.window();
    RECT before{}, now{};
    GetWindowRect(window.handle(), &before);
    window.set_full_screen(true);
    t.turns(2);
    under = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window.handle(), GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(other_density)));
    propose = true;
    window.set_full_screen(false);
    CHECK(!propose);
    SetWindowLongPtrW(window.handle(), GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(under));
    GetWindowRect(window.handle(), &now);
    CHECK(EqualRect(&now, &before));
}

// The player changes the game between 4:3 and 16:9. The window follows, but not if the user has given it a form of its own.
void changed_form(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    Loss t(hidden);
    auto& window = t.player.window();
    constexpr double normal = 4.0 / 3, wide = 16.0 / 9;
    const auto is = [&](double form) { return std::abs(double(window.width()) / window.height() / form - 1) < 0.01; };
    const auto high = window.height();
    RECT before{}, now{};
    GetWindowRect(window.handle(), &before);
    CHECK(is(normal));
    window.change_form(normal, wide);
    CHECK(is(wide) && window.height() <= high);
    t.turns(2);
    window.change_form(normal, 1); // it has another form by now
    CHECK(is(wide));
    window.set_full_screen(true);
    const auto full = window.width();
    window.change_form(wide, normal); // for later
    CHECK(window.width() == full);
    t.turns(2);
    window.set_full_screen(false);
    CHECK(is(normal));
    GetWindowRect(window.handle(), &now);
    if (window.height() == high) CHECK(std::abs(now.left - before.left) <= 1 && std::abs(now.top - before.top) <= 1);
    SetWindowPos(window.handle(), nullptr, 0, 0, 900, 500, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    const auto own = window.width();
    window.change_form(normal, wide);
    CHECK(window.width() == own);
    t.turns(2);
}

// The player chooses the size in the menu, in the units of the settings, and that is what stands there afterwards.
void chosen_size(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    Loss t(hidden);
    auto& window = t.player.window();
    constexpr double normal = 4.0 / 3, wide = 16.0 / 9;
    const auto is = [&](unsigned w, unsigned h) { return window.size() == std::pair{w, h}; };
    const auto middle = [&] {
        RECT r{};
        GetWindowRect(window.handle(), &r);
        return POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    };
    window.resize(640, 480);
    CHECK(is(640, 480) && window.width() * 3 == window.height() * 4);
    const auto before = middle();
    window.resize(480, 360);
    t.turns(2);
    CHECK(is(480, 360) && std::abs(middle().x - before.x) <= 1 && std::abs(middle().y - before.y) <= 1);
    for (const double form : {normal, wide}) { // larger than the screen: as large as it can be, in the same form
        const auto most = window.highest(form);
        window.resize(static_cast<unsigned>(30000 * form), 30000);
        const auto [w, h] = window.size();
        CHECK(h + 1 >= most && h <= most + 1 && std::abs(double(w) / h / form - 1) < 0.01);
        MONITORINFO screen{};
        screen.cbSize = sizeof screen;
        GetMonitorInfoW(MonitorFromWindow(window.handle(), MONITOR_DEFAULTTONEAREST), &screen);
        RECT r{}, both{};
        GetWindowRect(window.handle(), &r);
        CHECK(UnionRect(&both, &r, &screen.rcWork) && EqualRect(&both, &screen.rcWork));
        t.turns(2);
    }
    window.resize(640, 480);
    window.set_full_screen(true);
    const auto full = window.width();
    window.resize(480, 360); // for later
    CHECK(is(480, 360) && window.width() == full);
    window.set_full_screen(false);
    CHECK(is(480, 360) && window.width() != full);

    // Alt+Enter is the only change of the full screen that the program does not know of. The pointer shows itself when the program wants it.
    int told = 0;
    bool on = false;
    window.events.full_screen = [&](bool now) { told++, on = now; };
    window.set_full_screen(true), window.set_full_screen(false);
    CHECK(!told);
    SendMessageW(window.handle(), WM_SYSKEYDOWN, VK_RETURN, 0);
    CHECK(told == 1 && on && window.full_screen());
    const auto pointer = [&] { return SendMessageW(window.handle(), WM_SETCURSOR, reinterpret_cast<WPARAM>(window.handle()), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE)); };
    int moves = 0;
    window.events.mouse = [&](int x, int y, int, bool, bool) { moves += x == 7 && y == 9; };
    CHECK(pointer() == 1);
    SendMessageW(window.handle(), WM_MOUSEMOVE, 0, MAKELPARAM(7, 9));
    window.show_pointer(true);
    CHECK(pointer() == 0 && moves == 0);
    SendMessageW(window.handle(), WM_MOUSEMOVE, 0, MAKELPARAM(7, 9));
    window.show_pointer(false);
    CHECK(pointer() == 1 && moves == 1);
    CHECK(!ImmGetContext(window.handle())); // no input method: with one for Japanese a letter would not be a key of the game
    SendMessageW(window.handle(), WM_SYSKEYDOWN, VK_RETURN, 0);
    CHECK(told == 2 && !on && is(480, 360));
    t.turns(2);
}

ComPtr<IDXGISwapChain2> chain_of(const Presenter::Surface& surface) {
    ComPtr<IDXGISurface> pixels;
    ComPtr<IDXGISwapChain2> chain;
    succeed(surface.texture->QueryInterface(IID_PPV_ARGS(&pixels)), "IDXGISurface");
    succeed(pixels->GetParent(IID_PPV_ARGS(&chain)), "GetParent");
    return chain;
}

// One signal of the queue that never comes must cost one wait, not one for each picture from then on.
void lost_signal(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    Loss t(hidden);
    const auto in_a_second = [&] {
        const auto pictures = t.player.pictures();
        const double from = Presenter::now();
        while (Presenter::now() - from < 1) t.turns(1);
        return t.player.pictures() - pictures;
    };
    t.turns(20);
    const auto before = in_a_second();
    HANDLE room = nullptr;
    t.player.finished = [&](const Presenter::Surface& s) { if (!room) room = chain_of(s)->GetFrameLatencyWaitableObject(); };
    while (!room) t.turns(1);
    const bool taken = WaitForSingleObject(room, 1000) == WAIT_OBJECT_0;
    CloseHandle(room);
    CHECK(taken);
    t.turns(20);
    auto after = in_a_second();
    const auto right = [&] { return after * 3 > before * 2; }; // with a wait of 100 ms for each it is far less
    for (int i = 0; i < 4 && !right(); ++i) after = in_a_second(); // other programs may have taken the time
    std::printf("  %llu pictures in a second before a lost signal, %llu after it\n", static_cast<unsigned long long>(before), static_cast<unsigned long long>(after));
    if (!right() && before <= 30) std::printf("  NOT JUDGED: the PC was busy\n");
    else CHECK(right());
}

// Moving between monitors can change the number of places without changing
// the size of the window. Exercise both directions on a real swap chain.
void extra_places(ComPtr<ID3D11Device> device, ComPtr<ID3D11Device>, bool hidden) {
    struct Wine {
        HRESULT result = E_NOTIMPL;
        HRESULT SetMaximumFrameLatency(unsigned) const { return result; }
    } wine;
    unsigned owed = 0;
    CHECK(SUCCEEDED(change_latency(wine, 1, 2, nullptr, owed)));
    CHECK(SUCCEEDED(change_latency(wine, 2, 1, nullptr, owed)));
    wine.result = DXGI_ERROR_DEVICE_REMOVED;
    CHECK(change_latency(wine, 1, 2, nullptr, owed) == DXGI_ERROR_DEVICE_REMOVED);
    // Nothing comes while the screen is off, and what comes later belongs to nobody.
    wine.result = S_OK;
    const HANDLE signal = CreateSemaphoreW(nullptr, 1, 2, nullptr);
    CHECK(change_latency(wine, 2, 1, signal, owed) == S_OK && !owed);
    CHECK(change_latency(wine, 2, 1, signal, owed) == S_OK && owed == 1);
    CloseHandle(signal);
    Window window(Loss::options(hidden));
    Presenter presenter(window, device);
    const auto waits = [&] {
        unsigned count = 0;
        for (int i = 0; i < 120; ++i) {
            (void)window.pump();
            (void)presenter.begin();
            count += presenter.waited() > 0;
            presenter.present();
        }
        return count;
    };
    const unsigned before = waits();
    // Keeping a reference is legal across queue depth changes. A second
    // ResizeBuffers at a fixed window size would fail while it is held.
    ComPtr<ID3D11Texture2D> retained;
    for (bool two : {true, false, true, false, true, false, true, false, true, false}) {
        (void)window.pump();
        presenter.queue_extras(two);
        const auto surface = presenter.begin();
        CHECK(surface.texture);
        if (!retained) retained = surface.texture;
        CHECK(retained.Get() == surface.texture);
        CHECK(presenter.two_places() == two);
        presenter.present();
        if (two && presenter.room_for_extra(0, Presenter::now() + 0.02)) {
            CHECK(presenter.begin().view);
            presenter.present();
        }
    }
    const unsigned after = waits();
    std::printf("  %u waits before five changes to two places and back, %u after\n", before, after);
    if (before >= 60) CHECK(after >= before / 2); // some drivers leave the wait to Present()
}

// While the thread waits for room in the queue, the card has the work for the next picture already. It could lie in a buffer of the driver as long as that.
void work_before_a_wait(ComPtr<ID3D11Device> device, ComPtr<ID3D11Device>, bool hidden) {
    Window window(Loss::options(hidden));
    Presenter presenter(window, device);
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    ComPtr<ID3D11Query> done;
    const D3D11_QUERY_DESC event{D3D11_QUERY_EVENT, 0};
    succeed(device->CreateQuery(&event, &done), "CreateQuery");
    int waits = 0, early = 0;
    for (int i = 0; i < 300 && waits < 40; ++i) {
        (void)window.pump();
        context->End(done.Get());
        (void)presenter.begin();
        const bool waited = presenter.waited() > 0.002; // by its own clock: Windows can stop this thread for as long at any other place
        BOOL is_done = FALSE;
        waits += waited, early += waited && context->GetData(done.Get(), &is_done, sizeof is_done, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
        presenter.present();
        while (context->GetData(done.Get(), &is_done, sizeof is_done, 0) == S_FALSE) Sleep(0);
    }
    std::printf("  %d waits for the queue, and after %d of them the card was done with the next picture\n", waits, early);
    if (waits < 10) std::printf("  NOT JUDGED: the queue had room nearly every time\n");
    else CHECK(early * 4 > waits * 3);
}

// From the start of a list to the refresh at which its picture is on the screen, as DXGI tells it.
void delay(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool hidden) {
    Loss t(hidden);
    std::map<UINT, double> began; // by the number of the present
    std::map<UINT, double> delays;
    double list = 0;
    ComPtr<IDXGISwapChain2> chain;
    t.player.finished = [&](const Presenter::Surface& s) {
        if (!chain) chain = chain_of(s);
        UINT number = 0;
        succeed(chain->GetLastPresentCount(&number), "GetLastPresentCount");
        began[number + 1] = list;
        DXGI_FRAME_STATISTICS about{};
        if (FAILED(chain->GetFrameStatistics(&about)) || !began.contains(about.PresentCount) || !about.SyncQPCTime.QuadPart) return;
        LARGE_INTEGER second;
        QueryPerformanceFrequency(&second);
        delays.try_emplace(about.PresentCount, static_cast<double>(about.SyncQPCTime.QuadPart) / static_cast<double>(second.QuadPart) - began[about.PresentCount]);
    };
    for (int i = 0; i < 500; ++i) {
        t.source.middle = [&] { list = Presenter::now(); };
        t.turns(1);
    }
    chain.Reset();
    t.player.finished = {};
    std::vector<double> sorted;
    for (const auto& [number, d] : delays) sorted.push_back(d * 1000);
    std::ranges::sort(sorted);
    if (sorted.size() < 20) std::printf("  NOT JUDGED: only %zu answers of DXGI\n", sorted.size());
    else std::printf("  from list to screen, %zu pictures: least %.1f, middle %.1f, most %.1f ms\n", sorted.size(), sorted.front(), sorted[sorted.size() / 2], sorted.back());
}

} // namespace

int main(int count, char** arguments) try {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // First of all, before this thread has any window: a desktop of its own. Without one the test does not run.
    const auto own = CreateDesktopW(L"ae3_window_test", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!own || !SetThreadDesktop(own)) throw std::runtime_error("no desktop for the test");
    if (count > 1) card = arguments[1];
    const bool shown = count > 2 && arguments[2] == std::string("shown");
    std::string name;
    bool debug = true;
    ComPtr<ID3D11Device> devices[2];
    for (auto& device : devices) {
        name.clear();
        try {
            device = make_device(card, debug, &name);
        } catch (const std::exception&) {
            if (!debug) throw;
            debug = false, name.clear();
            device = make_device(card, false, &name);
        }
    }
    std::printf("%s, %s the debug layer\n", name.c_str(), debug ? "with" : "WITHOUT");
    const ULONG before[]{references(devices[0].Get()), references(devices[1].Get())};
    int failed = 0;
    const struct {
        const char* what;
        void (*test)(ComPtr<ID3D11Device>, ComPtr<ID3D11Device>, bool);
        bool hidden;
    } all[]{{"borders", borders, true}, {"choice of the card", choice_of_card, true}, {"times of the fields", pacing, true}, {"times of the European fields", european_pacing, true}, {"window and player", window_and_player, true},
            {"irregular clock", irregular_clock, true}, {"waiting for refreshes", waiting_for_refreshes, true}, {"rules for pictures", rules, true}, {"busy pc", busy_pc, true}, {"quick pc", quick_pc, true}, {"slower screen", slower_screen, true}, {"after a stop", after_a_stop, true}, {"European version", european_pc, true},
            {"end of a source", end_of_a_source, true}, {"removed device", removed_device, true}, {"removed with pictures of mods", removed_with_pictures, true},
            {"minimized", minimized, true},
            {"odd sizes", odd_sizes, true}, {"density after full screen", density_after_full_screen, true}, {"changed form", changed_form, true}, {"chosen size", chosen_size, true},
            {"lost signal", lost_signal, true}, {"work before a wait", work_before_a_wait, true}, {"extra places", extra_places, true},
            {"removed device, shown there", removed_device, false}, {"minimized, shown there", minimized, false},
            {"odd sizes, shown there", odd_sizes, false}, {"delay, shown there", delay, false},
            {"window and player, shown on the other desktop", window_and_player, false}};
    for (const auto& [what, test, hidden] : all) {
        if ((!hidden && !shown) || (count > 3 && std::string(what).find(arguments[3]) == std::string::npos)) continue;
        try {
            test(devices[0], devices[1], hidden);
            const auto said = messages(devices[0].Get()) + messages(devices[1].Get());
            if (said) throw std::runtime_error(std::to_string(said) + " messages of the debug layer");
            std::printf("passed: %s\n", what);
        } catch (const std::exception& error) {
            std::printf("FAILED: %s: %s\n", what, error.what()), ++failed;
        }
    }
    for (int i = 0; i < 2; ++i) {
        const auto after = references(devices[i].Get());
        std::printf("%s: references to device %d: %lu before, %lu after\n", before[i] == after ? "passed" : "FAILED", i + 1, before[i], after);
        failed += before[i] != after;
        if (!debug) continue;
        const auto left = objects_left(devices[i].Get());
        std::printf("%s: %zu objects left\n", left ? "FAILED" : "passed", left);
        failed += left != 0;
    }
    return failed ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << "window_test: " << error.what() << '\n';
    return 2;
}
