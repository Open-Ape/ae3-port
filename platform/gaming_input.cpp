#include "polled_controllers.h"

#include <windows.h>

#include <combaseapi.h>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Gaming.Input.h>

#include <algorithm>
#include <map>

#undef small // a leftover of Windows

namespace platform {
namespace {

namespace input = winrt::Windows::Gaming::Input;

class OtherController final : public Polled {
public:
    OtherController(input::Gamepad pad, std::string label, std::wstring_view identity)
        : Polled(std::move(label), "other", "other", device_token(identity)), pad_(std::move(pad)) {}
    void unplugged() { leave(); }
    void poll(bool focused) override {
        try {
            using enum input::GamepadButtons;
            using namespace button;
            static constexpr std::pair<input::GamepadButtons, std::uint16_t> same[]{
                {DPadUp, up}, {DPadDown, down}, {DPadLeft, left}, {DPadRight, right}, {Menu, start}, {View, select},
                {LeftThumbstick, l3}, {RightThumbstick, r3}, {LeftShoulder, l1}, {RightShoulder, r1},
                {A, cross}, {B, circle}, {X, square}, {Y, triangle}};
            const auto r = pad_.GetCurrentReading();
            Reading reading;
            for (const auto& [theirs, ours] : same)
                if ((r.Buttons & theirs) == theirs) reading.now.buttons |= ours;
            const auto way = [](double v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0, 1.0) * 255 + 0.5); };
            reading.triggers(way(r.LeftTrigger), way(r.RightTrigger));
            reading.sticks(r.LeftThumbstickX, -r.LeftThumbstickY, r.RightThumbstickX, -r.RightThumbstickY, 0.08);
            publish(reading);
            if (const auto force = force_due(focused)) pad_.Vibration({force->large / 255.0, force->small / 255.0, 0, 0});
        } catch (const winrt::hresult_error&) {
            leave();
        }
    }

private:
    input::Gamepad pad_;
};

} // namespace

struct GamingInput::State {
    bool usable = true, answered = false;
    std::map<winrt::hstring, std::shared_ptr<OtherController>> open; // by Windows' name for the device
};

GamingInput::GamingInput() : state_(std::make_unique<State>()) {
    // COM for this and all other threads, until the program ends. It is never given back: the game may hold a controller longer
    // than this object lives, and C++/WinRT keeps things of its own.
    static CO_MTA_USAGE_COOKIE forever;
    static const bool ready = SUCCEEDED(CoIncrementMTAUsage(&forever));
    state_->usable = ready;
}

GamingInput::~GamingInput() = default;

std::vector<std::shared_ptr<Polled>> GamingInput::look(const std::function<bool(unsigned, unsigned)>& skip) {
    std::vector<std::shared_ptr<Polled>> fresh;
    if (!state_->usable) return fresh;
    auto& open = state_->open;
    std::erase_if(open, [](const auto& entry) { return entry.second->gone(); });
    try {
        std::vector<winrt::hstring> there;
        bool all_answered = true;
        for (const auto& raw : input::RawGameController::RawGameControllers()) {
            try {
                if (skip(raw.HardwareVendorId(), raw.HardwareProductId())) continue;
                const auto id = raw.NonRoamableId();
                there.push_back(id);
                if (open.contains(id)) continue;
                if (const auto pad = input::Gamepad::FromGameController(raw)) { // nothing if Windows does not know its layout
                    auto made = std::make_shared<OtherController>(pad, winrt::to_string(raw.DisplayName()), id);
                    open.emplace(id, made), fresh.push_back(std::move(made));
                }
            } catch (const winrt::hresult_error&) { // it is being unplugged just now
                all_answered = false;
            }
        }
        state_->answered = true;
        for (const auto& [id, controller] : open)
            if (all_answered && std::ranges::find(there, id) == there.end()) controller->unplugged();
    } catch (const winrt::hresult_error&) {
        if (!state_->answered) state_->usable = false; // a Windows without it: the others still work
    }
    return fresh;
}

} // namespace platform
