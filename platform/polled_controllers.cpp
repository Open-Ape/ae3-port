#include "polled_controllers.h"

#include "sony_controllers.h"
#include "switch2.h"

#include <xinput.h>

#include <algorithm>
#include <array>

namespace platform {
namespace {

constexpr LONGLONG between_polls = 20'000; // 2 ms in Windows' unit: such a controller has news every 4 to 8 ms
constexpr double between_looks = 3.0;      // for empty places, in case Windows does not say that something was plugged in

class XinputController final : public Polled {
public:
    explicit XinputController(DWORD index) : Polled("Xbox controller", "xbox", "other", std::to_string(index + 1)), index_(index) {}
    void poll(bool focused) override {
        XINPUT_STATE state{};
        if (XInputGetState(index_, &state) != ERROR_SUCCESS) return leave();
        const auto& g = state.Gamepad;
        publish(from_xinput(g.wButtons, g.bLeftTrigger, g.bRightTrigger, g.sThumbLX, g.sThumbLY, g.sThumbRX, g.sThumbRY));
        if (const auto force = force_due(focused)) {
            XINPUT_VIBRATION v{static_cast<WORD>(force->large * 257), static_cast<WORD>(force->small * 257)};
            XInputSetState(index_, &v);
        }
    }

private:
    DWORD index_;
};

// Steam makes its controllers inside of the program that it has started, so that Windows knows no device of them. But XInput's library can tell the maker and
// the model behind a place, with a function that has a number instead of a name (since Windows 8), and Steam gives the numbers of its own. As in SDL.
bool made_by_steam(DWORD place) {
    struct Answer {
        XINPUT_CAPABILITIES usual;
        WORD maker, model, unknown[4];
    } answer{};
    using Ask = DWORD(WINAPI*)(DWORD always_one, DWORD place, DWORD flags, Answer*);
    static const auto ask = reinterpret_cast<Ask>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"xinput1_4.dll"), MAKEINTRESOURCEA(108))));
    return ask && ask(1, place, 0, &answer) == ERROR_SUCCESS && answer.maker == 0x28DE && answer.model == 0x11FF;
}

} // namespace

Reading from_xinput(std::uint16_t buttons, std::uint8_t l2, std::uint8_t r2, std::int16_t lx, std::int16_t ly, std::int16_t rx,
                     std::int16_t ry) {
    using namespace button;
    constexpr struct {
        std::uint16_t theirs, ours;
    } same[]{{XINPUT_GAMEPAD_DPAD_UP, up},          {XINPUT_GAMEPAD_DPAD_DOWN, down},        {XINPUT_GAMEPAD_DPAD_LEFT, left},
             {XINPUT_GAMEPAD_DPAD_RIGHT, right},    {XINPUT_GAMEPAD_START, start},           {XINPUT_GAMEPAD_BACK, select},
             {XINPUT_GAMEPAD_LEFT_THUMB, l3},       {XINPUT_GAMEPAD_RIGHT_THUMB, r3},        {XINPUT_GAMEPAD_LEFT_SHOULDER, l1},
             {XINPUT_GAMEPAD_RIGHT_SHOULDER, r1},   {XINPUT_GAMEPAD_A, cross},               {XINPUT_GAMEPAD_B, circle},
             {XINPUT_GAMEPAD_X, square},            {XINPUT_GAMEPAD_Y, triangle}};
    Reading reading;
    for (const auto& b : same)
        if (buttons & b.theirs) reading.now.buttons |= b.ours;
    reading.triggers(l2, r2);
    const auto part = [](std::int16_t v) { return v / (v < 0 ? 32768.0 : 32767.0); };
    // Microsoft recommends 0.24 of the way as dead. The game has a dead zone itself, so this is only what a worn stick needs.
    constexpr double rest = 0.08;
    reading.sticks(part(lx), -part(ly), part(rx), -part(ry), rest); // up is positive here
    return reading;
}

bool served_already(const std::vector<std::wstring>& paths, unsigned vendor, unsigned product) {
    if (vendor == 0x045E || SonyControllers::knows(vendor, product)) return true; // Microsoft's own all speak XInput
    bool ordinary = false;
    for (const auto& path : paths) {
        if (number_in_path(path, L"vid") != vendor || number_in_path(path, L"pid") != product) continue;
        if (switch2::pro(vendor, product) && path.find(L"&mi_00") != path.npos) return true;
        if (path.find(L"ig_") != path.npos) return true;
        ordinary = true;
    }
    return !ordinary;
}

PolledControllers::PolledControllers(Focused focused, Found found)
    : focused_(std::move(focused)), found_(std::move(found)), thread_([this] { run(); }) {}

PolledControllers::~PolledControllers() {
    SetEvent(stop_.get());
    thread_.join();
}

void PolledControllers::run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    GamingInput others;
    std::array<std::shared_ptr<Polled>, XUSER_MAX_COUNT> places;
    std::vector<std::shared_ptr<Polled>> active;
    // Without this kind of timer (Windows before 1803) a wait takes up to 16 ms.
    const Handle timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
    double looked = -1e9;
    int soon = 3; // a device needs a moment between the news of it and its first answer, and so does Windows at the start
    const auto serve = [&] {
        std::erase_if(active, [](const auto& c) { return c->gone(); });
        const bool focused = !active.empty() && focused_();
        for (const auto& c : active) c->poll(focused);
    };
    for (;;) {
        if (const auto now = seconds(); now - looked > (soon ? 0.7 : between_looks)) {
            looked = now, soon = std::max(0, soon - 1);
            std::vector<std::shared_ptr<Polled>> fresh;
            for (DWORD i = 0; i < places.size(); ++i) {
                serve(); // whoever plays must not wait for the search
                XINPUT_STATE state{};
                if ((places[i] && !places[i]->gone()) || XInputGetState(i, &state) != ERROR_SUCCESS) continue;
                fresh.push_back(places[i] = std::make_shared<XinputController>(i));
            }
            const auto paths = hid_paths();
            // Of all others it is not known which device is behind which place. But when more places are taken than devices are plugged in for XInput,
            // a program makes one of them up, and it can be any of them.
            std::array<bool, XUSER_MAX_COUNT> steam{};
            std::ptrdiff_t unknown = 0;
            for (DWORD i = 0; i < places.size(); ++i)
                if (places[i] && !places[i]->gone()) steam[i] = made_by_steam(i), unknown += !steam[i];
            const auto plugged_in = std::ranges::count_if(paths, [](const auto& path) { return path.find(L"ig_") != path.npos && !made_up(path); });
            for (DWORD i = 0; i < places.size(); ++i)
                if (places[i]) places[i]->set_made_up(steam[i] || unknown > plugged_in, steam[i]);
            for (auto& c : fresh) active.push_back(c), found_(c);
            serve();
            for (auto& other : others.look([&](unsigned v, unsigned p) { return served_already(paths, v, p); })) active.push_back(other), found_(other);
        }
        serve();

        DWORD wait = active.empty() ? (soon ? 700 : static_cast<DWORD>(between_looks * 1000)) : 2;
        const HANDLE events[]{stop_.get(), look_.get(), timer.get()};
        LARGE_INTEGER due{};
        due.QuadPart = -between_polls;
        const bool timed = !active.empty() && timer && SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE);
        const auto woken = WaitForMultipleObjects(timed ? 3 : 2, events, FALSE, timed ? 100 : wait);
        if (woken == WAIT_OBJECT_0) break;
        if (woken == WAIT_OBJECT_0 + 1) soon = 3, looked = -1e9;
    }
    for (const auto& c : active) c->order({}), c->poll(false); // nobody else would stop the motors
}

} // namespace platform
