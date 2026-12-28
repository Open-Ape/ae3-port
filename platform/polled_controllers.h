// Controllers that have to be asked again and again: those of XInput, and what only Windows.Gaming.Input knows.
//
// A thread of its own asks. XInput may take its time for a controller that has just been unplugged or is not there, and nobody
// outside knows what it locks meanwhile, so the game's thread never calls it.
#pragma once

#include "controller.h"
#include "windows_things.h"

#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace platform {

class Polled : public Controller {
public:
    using Controller::Controller;
    using Controller::set_made_up;
    virtual void poll(bool focused) = 0; // reads it and serves its motors
};

class PolledControllers {
public:
    using Found = std::function<void(std::shared_ptr<Controller>)>; // from the other thread
    PolledControllers(Focused focused, Found found);
    ~PolledControllers();
    void look_soon() { SetEvent(look_.get()); } // something has been plugged in

private:
    void run();

    Focused focused_;
    Found found_;
    Handle stop_ = make_event(true), look_ = make_event(false);
    std::thread thread_;
};

[[nodiscard]] Reading from_xinput(std::uint16_t buttons, std::uint8_t l2, std::uint8_t r2, std::int16_t lx, std::int16_t ly,
                                   std::int16_t rx, std::int16_t ry); // the fields of XINPUT_GAMEPAD

// Whether a controller is served by XInput or as one of Sony's, so that Windows.Gaming.Input must not bring it a second time.
// Windows marks what XInput serves with IG_ in the path of the device. But by cable and by Microsoft's own radio such a path has
// numbers that belong to the driver (045E, 02FF), not to the controller. So one that has no ordinary path with its numbers is left out too.
[[nodiscard]] bool served_already(const std::vector<std::wstring>& paths, unsigned vendor, unsigned product);

// gaming_input.cpp. All others that Windows has a layout for.
class GamingInput {
public:
    GamingInput();
    ~GamingInput();
    [[nodiscard]] std::vector<std::shared_ptr<Polled>> look(const std::function<bool(unsigned vendor, unsigned product)>& skip);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace platform
